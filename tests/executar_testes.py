"""Suite de testes automatizados do Motor de Armazenamento Persistente (ED2)."""

from __future__ import annotations

import argparse
import json
import os
import random
import subprocess
import sys
import tempfile
from pathlib import Path


RAIZ = Path(__file__).resolve().parent.parent


def detectar_comando_execucao(binario_informado: str | None) -> list[str]:
    if binario_informado:
        return [binario_informado]
    if os.name == "nt":
        exe = RAIZ / "build" / "motor_armazenamento.exe"
        if exe.exists():
            return [str(exe)]
        raise FileNotFoundError(
            "Binario Windows nao encontrado em build/motor_armazenamento.exe. "
            "Compile antes ou informe --binario."
        )
    return ["bash", str(RAIZ / "run.sh")]


def executar_motor(
    cmd_base: list[str],
    dir_dados: Path,
    caminho_entrada: Path,
    caminho_saida: Path,
    args_extras: list[str] | None = None,
) -> subprocess.CompletedProcess[str]:
    cmd = [
        *cmd_base,
        "--data-dir",
        str(dir_dados),
        "--input",
        str(caminho_entrada),
        "--output",
        str(caminho_saida),
    ]
    if args_extras:
        cmd.extend(args_extras)
    resultado = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8")
    if resultado.returncode != 0:
        raise AssertionError(
            f"Motor falhou com codigo {resultado.returncode}.\n"
            f"STDERR: {resultado.stderr}\nSTDOUT: {resultado.stdout}"
        )
    return resultado


def gravar_jsonl(caminho: Path, linhas: list[dict | str]) -> None:
    with caminho.open("w", encoding="utf-8", newline="\n") as f:
        for item in linhas:
            if isinstance(item, str):
                f.write(item + "\n")
            else:
                f.write(json.dumps(item, ensure_ascii=False, separators=(",", ":")) + "\n")


def ler_jsonl(caminho: Path) -> list[dict]:
    linhas = []
    for raw in caminho.read_text(encoding="utf-8").splitlines():
        if raw.strip():
            linhas.append(json.loads(raw))
    return linhas


def teste_workload_publico(cmd_base: list[str], tmp: Path) -> None:
    dir_dados = tmp / "publico_dados"
    out_setup = tmp / "publico_setup.out.jsonl"
    out_restart = tmp / "publico_restart.out.jsonl"

    publico = RAIZ / "workloads" / "public"
    check_script = RAIZ / "scripts" / "check_results.py"

    if (publico / "persistence-setup.jsonl").exists() and check_script.exists():
        executar_motor(cmd_base, dir_dados, publico / "persistence-setup.jsonl", out_setup)
        executar_motor(cmd_base, dir_dados, publico / "persistence-restart.jsonl", out_restart)

        for esperado, recebido in [
            (publico / "persistence-setup.expected.jsonl", out_setup),
            (publico / "persistence-restart.expected.jsonl", out_restart),
        ]:
            verif = subprocess.run(
                [sys.executable, str(check_script), str(esperado), str(recebido)],
                capture_output=True,
                text=True,
                encoding="utf-8",
            )
            assert verif.returncode == 0, f"check_results.py falhou: {verif.stdout} {verif.stderr}"
        return

    # Execucao autossuficiente quando workloads/public e scripts/ nao estao no pacote entregue.
    in_setup = tmp / "setup.jsonl"
    in_restart = tmp / "restart.jsonl"
    gravar_jsonl(
        in_setup,
        [
            {"id": 1, "op": "put", "key": 10, "value": "alfa"},
            {"id": 2, "op": "put", "key": 20, "value": "beta"},
            {"id": 3, "op": "get", "key": 10},
            {"id": 4, "op": "put", "key": 10, "value": "alfa-v2"},
            {"id": 5, "op": "get", "key": 10},
            {"id": 6, "op": "delete", "key": 20},
            {"id": 7, "op": "get", "key": 20},
            {"id": 8, "op": "verify"},
        ],
    )
    gravar_jsonl(
        in_restart,
        [
            {"id": 9, "op": "get", "key": 10},
            {"id": 10, "op": "get", "key": 20},
            {"id": 11, "op": "put", "key": 20, "value": "beta-reinserido"},
            {"id": 12, "op": "get", "key": 20},
            {"id": 13, "op": "verify"},
        ],
    )
    executar_motor(cmd_base, dir_dados, in_setup, out_setup)
    executar_motor(cmd_base, dir_dados, in_restart, out_restart)

    assert ler_jsonl(out_setup) == [
        {"id": 1, "status": "ok"},
        {"id": 2, "status": "ok"},
        {"id": 3, "status": "ok", "value": "alfa"},
        {"id": 4, "status": "ok"},
        {"id": 5, "status": "ok", "value": "alfa-v2"},
        {"id": 6, "status": "ok"},
        {"id": 7, "status": "not_found"},
        {"id": 8, "status": "ok"},
    ]
    assert ler_jsonl(out_restart) == [
        {"id": 9, "status": "ok", "value": "alfa-v2"},
        {"id": 10, "status": "not_found"},
        {"id": 11, "status": "ok"},
        {"id": 12, "status": "ok", "value": "beta-reinserido"},
        {"id": 13, "status": "ok"},
    ]


def teste_limites_uint64_e_utf8(cmd_base: list[str], tmp: Path) -> None:
    dir_dados = tmp / "uint64_utf8"
    chaves = [
        0,
        1,
        (1 << 32) - 1,
        1 << 32,
        (1 << 63) - 1,
        1 << 63,
        (1 << 64) - 1,
    ]
    valores = [
        "",
        "x",
        "acao, coracao, cafe e acentuacao UTF-8",
        'aspas "duplas", barra \\ invertida,\nquebra de linha e\ttab',
        "emoji foguete \U0001F680 e fogo \U0001F525",
        "A" * 131072,  # 128 KiB
        "valor final no limite uint64 maximo",
    ]

    in1 = tmp / "u1.jsonl"
    out1 = tmp / "u1.out.jsonl"
    ops1 = []
    op_id = 1
    for k, v in zip(chaves, valores):
        ops1.append({"id": op_id, "op": "put", "key": k, "value": v})
        op_id += 1
    # Testa escape unicode UTF-16 surrogate pair diretamente no JSON bruto
    ops1.append('{"id":99,"op":"put","key":42,"value":"par \\uD83D\\uDE80 \\u00e9"}')
    ops1.append({"id": 100, "op": "verify"})
    gravar_jsonl(in1, ops1)
    executar_motor(cmd_base, dir_dados, in1, out1)
    res1 = ler_jsonl(out1)
    assert all(r["status"] == "ok" for r in res1), f"Falha na insercao: {res1}"

    # Reinicializa em novo processo e confere todos os valores + sobrescritas de tamanhos opostos.
    in2 = tmp / "u2.jsonl"
    out2 = tmp / "u2.out.jsonl"
    ops2 = []
    for idx, k in enumerate(chaves, start=1):
        ops2.append({"id": idx, "op": "get", "key": k})
    ops2.append({"id": 20, "op": "get", "key": 42})
    # Sobrescreve 128 KiB com string vazia e string vazia com 64 KiB
    ops2.append({"id": 21, "op": "put", "key": chaves[5], "value": ""})
    ops2.append({"id": 22, "op": "put", "key": chaves[0], "value": "B" * 65536})
    ops2.append({"id": 23, "op": "get", "key": chaves[5]})
    ops2.append({"id": 24, "op": "get", "key": chaves[0]})
    ops2.append({"id": 25, "op": "verify"})
    gravar_jsonl(in2, ops2)
    executar_motor(cmd_base, dir_dados, in2, out2)
    res2 = {r["id"]: r for r in ler_jsonl(out2)}

    for idx, v in enumerate(valores, start=1):
        assert res2[idx] == {"id": idx, "status": "ok", "value": v}
    assert res2[20] == {"id": 20, "status": "ok", "value": "par \U0001F680 \u00e9"}
    assert res2[23] == {"id": 23, "status": "ok", "value": ""}
    assert res2[24] == {"id": 24, "status": "ok", "value": "B" * 65536}
    assert res2[25] == {"id": 25, "status": "ok"}


def teste_colisoes_e_reaproveitamento_nos(cmd_base: list[str], tmp: Path) -> None:
    # Usa m = 7 compartimentos (mesmo exemplo dos slides da Aula 6) para forcar colisoes intensas.
    dir_dados = tmp / "colisoes_m7"
    in1 = tmp / "c1.jsonl"
    out1 = tmp / "c1.out.jsonl"

    ops1 = []
    op_id = 1
    for k in range(1, 201):
        ops1.append({"id": op_id, "op": "put", "key": k, "value": f"v1-{k}"})
        op_id += 1
    # Remove chaves pares (100 remocoes -> 100 nos na lista livre)
    for k in range(2, 201, 2):
        ops1.append({"id": op_id, "op": "delete", "key": k})
        op_id += 1
    # Delete idempotente em chave inexistente
    ops1.append({"id": op_id, "op": "delete", "key": 999999})
    op_id += 1
    ops1.append({"id": op_id, "op": "verify"})
    gravar_jsonl(in1, ops1)
    executar_motor(cmd_base, dir_dados, in1, out1, ["--compartimentos", "7"])
    assert all(r["status"] == "ok" for r in ler_jsonl(out1))

    tamanho_nos_apos_remocao = (dir_dados / "nos.dat").stat().st_size

    # Reinicia e insere 100 novas chaves (deve reaproveitar os 100 nos livres sem aumentar nos.dat!)
    in2 = tmp / "c2.jsonl"
    out2 = tmp / "c2.out.jsonl"
    ops2 = []
    op_id = 1
    for k in range(1001, 1101):
        ops2.append({"id": op_id, "op": "put", "key": k, "value": f"reuso-{k}"})
        op_id += 1
    # Reinsere algumas chaves removidas anteriormente
    for k in [2, 10, 100, 200]:
        ops2.append({"id": op_id, "op": "put", "key": k, "value": f"reinserida-{k}"})
        op_id += 1
    ops2.append({"id": op_id, "op": "verify"})
    gravar_jsonl(in2, ops2)
    executar_motor(cmd_base, dir_dados, in2, out2)
    assert all(r["status"] == "ok" for r in ler_jsonl(out2))

    # Apenas 4 nos adicionais foram alocados (os 100 primeiros reaproveitaram a lista livre).
    tamanho_nos_final = (dir_dados / "nos.dat").stat().st_size
    assert tamanho_nos_final == tamanho_nos_apos_remocao + 4 * 37, (
        f"Esperado reaproveitamento de nos livres: antes={tamanho_nos_apos_remocao}, "
        f"depois={tamanho_nos_final}"
    )

    # Reinicia novamente e confere chaves presentes e ausentes
    in3 = tmp / "c3.jsonl"
    out3 = tmp / "c3.out.jsonl"
    ops3 = [
        {"id": 1, "op": "get", "key": 1},
        {"id": 2, "op": "get", "key": 2},
        {"id": 3, "op": "get", "key": 4},
        {"id": 4, "op": "get", "key": 1050},
        {"id": 5, "op": "verify"},
    ]
    gravar_jsonl(in3, ops3)
    executar_motor(cmd_base, dir_dados, in3, out3)
    res3 = {r["id"]: r for r in ler_jsonl(out3)}
    assert res3[1] == {"id": 1, "status": "ok", "value": "v1-1"}
    assert res3[2] == {"id": 2, "status": "ok", "value": "reinserida-2"}
    assert res3[3] == {"id": 3, "status": "not_found"}
    assert res3[4] == {"id": 4, "status": "ok", "value": "reuso-1050"}
    assert res3[5] == {"id": 5, "status": "ok"}


def teste_deteccao_corrupcao_verify(cmd_base: list[str], tmp: Path) -> None:
    def preparar_base(nome: str) -> Path:
        dir_d = tmp / nome
        in_p = tmp / f"{nome}_in.jsonl"
        out_p = tmp / f"{nome}_out.jsonl"
        gravar_jsonl(
            in_p,
            [
                {"id": 1, "op": "put", "key": 10, "value": "integridade-ok"},
                {"id": 2, "op": "put", "key": 20, "value": "segundo-registro"},
                {"id": 3, "op": "verify"},
            ],
        )
        executar_motor(cmd_base, dir_d, in_p, out_p)
        assert all(r["status"] == "ok" for r in ler_jsonl(out_p))
        return dir_d

    # Caso 1: corrompe 1 byte no payload de valores.dat
    d1 = preparar_base("corr_valores")
    arq_val = d1 / "valores.dat"
    dados = bytearray(arq_val.read_bytes())
    dados[-1] ^= 0xFF
    arq_val.write_bytes(dados)
    in_v = tmp / "v1.jsonl"
    out_v = tmp / "v1.out.jsonl"
    gravar_jsonl(in_v, [{"id": 1, "op": "verify"}])
    executar_motor(cmd_base, d1, in_v, out_v)
    r1 = ler_jsonl(out_v)[0]
    assert r1["status"] == "error", f"VERIFY deveria detectar corrupcao em valores.dat: {r1}"

    # Caso 2: corrompe 1 byte em nos.dat
    d2 = preparar_base("corr_nos")
    arq_nos = d2 / "nos.dat"
    dados = bytearray(arq_nos.read_bytes())
    dados[40] ^= 0xAA
    arq_nos.write_bytes(dados)
    out_v2 = tmp / "v2.out.jsonl"
    executar_motor(cmd_base, d2, in_v, out_v2)
    r2 = ler_jsonl(out_v2)[0]
    assert r2["status"] == "error", f"VERIFY deveria detectar corrupcao em nos.dat: {r2}"

    # Caso 3: corrompe 1 byte no cabecalho de tab_hash.dat
    d3 = preparar_base("corr_tab")
    arq_tab = d3 / "tab_hash.dat"
    dados = bytearray(arq_tab.read_bytes())
    dados[10] ^= 0x01
    arq_tab.write_bytes(dados)
    out_v3 = tmp / "v3.out.jsonl"
    executar_motor(cmd_base, d3, in_v, out_v3)
    r3 = ler_jsonl(out_v3)[0]
    assert r3["status"] == "error", f"VERIFY deveria detectar corrupcao em tab_hash.dat: {r3}"

    # Caso 4: arquivo ausente (diretorio incompleto)
    d4 = preparar_base("corr_incompleto")
    (d4 / "valores.dat").unlink()
    out_v4 = tmp / "v4.out.jsonl"
    executar_motor(cmd_base, d4, in_v, out_v4)
    r4 = ler_jsonl(out_v4)[0]
    assert r4["status"] == "error", f"VERIFY deveria detectar arquivo ausente: {r4}"


def teste_erros_de_entrada_nao_corrompem(cmd_base: list[str], tmp: Path) -> None:
    dir_dados = tmp / "erros_entrada"
    in_p = tmp / "erros.jsonl"
    out_p = tmp / "erros.out.jsonl"

    gravar_jsonl(
        in_p,
        [
            {"id": 1, "op": "put", "key": 7, "value": "valido"},
            '{"id":2,"op":"put","key":-1,"value":"negativo"}',
            '{"id":3,"op":"put","key":18446744073709551616,"value":"overflow"}',
            '{"id":4,"op":"put","key":8}',
            '{"id":5,"op":"desconhecida","key":7}',
            "linha totalmente invalida nao json",
            {"id": 6, "op": "get", "key": 7},
            {"id": 7, "op": "verify"},
        ],
    )
    executar_motor(cmd_base, dir_dados, in_p, out_p)
    res = ler_jsonl(out_p)
    assert len(res) == 8
    assert res[0] == {"id": 1, "status": "ok"}
    assert res[1]["status"] == "error" and res[1]["id"] == 2
    assert res[2]["status"] == "error" and res[2]["id"] == 3
    assert res[3]["status"] == "error" and res[3]["id"] == 4
    assert res[4]["status"] == "error" and res[4]["id"] == 5
    assert res[5]["status"] == "error"
    assert res[6] == {"id": 6, "status": "ok", "value": "valido"}
    assert res[7] == {"id": 7, "status": "ok"}


def teste_aleatorio_com_reinicializacoes(cmd_base: list[str], tmp: Path) -> None:
    dir_dados = tmp / "aleatorio_persistencia"
    rng = random.Random(20261207)
    modelo: dict[int, str] = {}
    op_id = 1

    # Executa 3 rodadas separadas (processos independentes) sobre o mesmo diretorio.
    for rodada in range(1, 4):
        ops = []
        esperados = []
        for _ in range(1000):
            chave = rng.randint(0, 400)
            acao = rng.random()
            if acao < 0.45:
                tam = rng.choice([0, 5, 32, 256, 1024])
                valor = f"r{rodada}-k{chave}-" + ("z" * tam)
                ops.append({"id": op_id, "op": "put", "key": chave, "value": valor})
                modelo[chave] = valor
                esperados.append({"id": op_id, "status": "ok"})
            elif acao < 0.80:
                ops.append({"id": op_id, "op": "get", "key": chave})
                if chave in modelo:
                    esperados.append({"id": op_id, "status": "ok", "value": modelo[chave]})
                else:
                    esperados.append({"id": op_id, "status": "not_found"})
            else:
                ops.append({"id": op_id, "op": "delete", "key": chave})
                modelo.pop(chave, None)
                esperados.append({"id": op_id, "status": "ok"})
            op_id += 1

        ops.append({"id": op_id, "op": "verify"})
        esperados.append({"id": op_id, "status": "ok"})
        op_id += 1

        in_r = tmp / f"rand_{rodada}.jsonl"
        out_r = tmp / f"rand_{rodada}.out.jsonl"
        gravar_jsonl(in_r, ops)
        executar_motor(cmd_base, dir_dados, in_r, out_r)
        recebidos = ler_jsonl(out_r)
        assert recebidos == esperados, f"Divergencia na rodada {rodada} do teste aleatorio."


def main() -> int:
    parser = argparse.ArgumentParser(description="Executa a suite de testes do motor ED2.")
    parser.add_argument(
        "--binario",
        default=None,
        help="Caminho para o binario compilado (no Linux, por padrao usa ./run.sh).",
    )
    args = parser.parse_args()

    cmd_base = detectar_comando_execucao(args.binario)
    testes = [
        ("Workload publico oficial (setup + restart + check_results.py)", teste_workload_publico),
        ("Limites uint64, valores variaveis (0B..128KiB) e UTF-8/escapes", teste_limites_uint64_e_utf8),
        ("Colisoes intensas (m=7), remocao e reaproveitamento de nos livres", teste_colisoes_e_reaproveitamento_nos),
        ("Deteccao de corrupcao pelo VERIFY (valores, nos, cabecalho, ausente)", teste_deteccao_corrupcao_verify),
        ("Tratamento claro de entradas JSON invalidas sem corrupcao", teste_erros_de_entrada_nao_corrompem),
        ("3000 operacoes aleatorias com 3 reinicializacoes e verificacao", teste_aleatorio_com_reinicializacoes),
    ]

    with tempfile.TemporaryDirectory(prefix="ed2_testes_") as tmp_str:
        tmp = Path(tmp_str)
        for nome, fn in testes:
            fn(cmd_base, tmp)
            print(f"[PASS] {nome}")

    print(f"\nTodos os {len(testes)} conjuntos de testes passaram com sucesso!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
