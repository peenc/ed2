"""Executa dois workloads de avaliacao e coleta metricas reais para o relatorio."""

from __future__ import annotations

import argparse
import ctypes
import json
import os
import random
import subprocess
import sys
import tempfile
import time
from pathlib import Path


RAIZ = Path(__file__).resolve().parent.parent


class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
    _fields_ = [
        ("cb", ctypes.c_ulong),
        ("PageFaultCount", ctypes.c_ulong),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
    ]


def detectar_comando(binario: str | None) -> list[str]:
    if binario:
        return [binario]
    if os.name == "nt":
        return [str(RAIZ / "build" / "motor_armazenamento.exe")]
    return ["bash", str(RAIZ / "run.sh")]


def executar_com_metricas(
    cmd_base: list[str], dir_dados: Path, entrada: Path, saida: Path
) -> tuple[float, int | None]:
    cmd = [
        *cmd_base,
        "--data-dir",
        str(dir_dados),
        "--input",
        str(entrada),
        "--output",
        str(saida),
    ]
    inicio = time.perf_counter()
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    pico_ram_bytes: int | None = None

    if os.name == "nt":
        psapi = ctypes.WinDLL("psapi.dll")
        counters = PROCESS_MEMORY_COUNTERS()
        counters.cb = ctypes.sizeof(PROCESS_MEMORY_COUNTERS)
        while proc.poll() is None:
            if psapi.GetProcessMemoryInfo(
                int(proc._handle), ctypes.byref(counters), counters.cb
            ):
                pico_ram_bytes = max(pico_ram_bytes or 0, int(counters.PeakWorkingSetSize))
            time.sleep(0.005)
        if psapi.GetProcessMemoryInfo(
            int(proc._handle), ctypes.byref(counters), counters.cb
        ):
            pico_ram_bytes = max(pico_ram_bytes or 0, int(counters.PeakWorkingSetSize))

    _, stderr = proc.communicate()
    duracao = time.perf_counter() - inicio
    if proc.returncode != 0:
        raise RuntimeError(f"Falha ao executar motor: {stderr.decode('utf-8', errors='replace')}")
    return duracao, pico_ram_bytes


def tamanhos_arquivos(dir_dados: Path) -> dict[str, int]:
    return {
        nome: (dir_dados / nome).stat().st_size
        for nome in ("tab_hash.dat", "nos.dat", "valores.dat")
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Coleta metricas de dois workloads para o relatorio.")
    parser.add_argument("--binario", default=None)
    args = parser.parse_args()
    cmd_base = detectar_comando(args.binario)

    with tempfile.TemporaryDirectory(prefix="ed2_bench_") as tmp_str:
        tmp = Path(tmp_str)

        # --- WORKLOAD 1: Workload de persistencia (setup + restart) ---
        dir_w1 = tmp / "w1_dados"
        publico = RAIZ / "workloads" / "public"
        out_w1_a = tmp / "w1_setup.out.jsonl"
        out_w1_b = tmp / "w1_restart.out.jsonl"

        in_w1_a = publico / "persistence-setup.jsonl"
        in_w1_b = publico / "persistence-restart.jsonl"
        if not (in_w1_a.exists() and in_w1_b.exists()):
            in_w1_a = tmp / "w1_setup.jsonl"
            in_w1_b = tmp / "w1_restart.jsonl"
            in_w1_a.write_text(
                "\n".join([
                    '{"id":1,"op":"put","key":10,"value":"alfa"}',
                    '{"id":2,"op":"put","key":20,"value":"beta"}',
                    '{"id":3,"op":"get","key":10}',
                    '{"id":4,"op":"put","key":10,"value":"alfa-v2"}',
                    '{"id":5,"op":"get","key":10}',
                    '{"id":6,"op":"delete","key":20}',
                    '{"id":7,"op":"get","key":20}',
                    '{"id":8,"op":"verify"}',
                ]) + "\n",
                encoding="utf-8",
            )
            in_w1_b.write_text(
                "\n".join([
                    '{"id":9,"op":"get","key":10}',
                    '{"id":10,"op":"get","key":20}',
                    '{"id":11,"op":"put","key":20,"value":"beta-reinserido"}',
                    '{"id":12,"op":"get","key":20}',
                    '{"id":13,"op":"verify"}',
                ]) + "\n",
                encoding="utf-8",
            )

        t1_a, ram1_a = executar_com_metricas(cmd_base, dir_w1, in_w1_a, out_w1_a)
        t1_b, ram1_b = executar_com_metricas(cmd_base, dir_w1, in_w1_b, out_w1_b)

        check_py = RAIZ / "scripts" / "check_results.py"
        if check_py.exists() and (publico / "persistence-setup.expected.jsonl").exists():
            for esp, rec in [
                (publico / "persistence-setup.expected.jsonl", out_w1_a),
                (publico / "persistence-restart.expected.jsonl", out_w1_b),
            ]:
                r = subprocess.run(
                    [sys.executable, str(check_py), str(esp), str(rec)],
                    capture_output=True,
                    text=True,
                    check=True,
                )
                assert "PASS" in r.stdout

        tam_w1 = tamanhos_arquivos(dir_w1)

        # --- WORKLOAD 2: Carga sintetica mista (~30 MB em disco, 20.002 operacoes, 2 fases) ---
        dir_w2 = tmp / "w2_dados"
        in_w2_a = tmp / "w2_fase1.jsonl"
        out_w2_a = tmp / "w2_fase1.out.jsonl"
        in_w2_b = tmp / "w2_fase2.jsonl"
        out_w2_b = tmp / "w2_fase2.out.jsonl"

        rng = random.Random(42)
        modelo: dict[int, str] = {}
        op_id = 1

        # Fase 1: 10.000 PUTs (valores de 64 B a 4096 B) + 3.000 sobrescritas + 2.000 DELETEs + VERIFY
        with in_w2_a.open("w", encoding="utf-8", newline="\n") as f:
            for k in range(1, 10001):
                tam = rng.choice([64, 256, 1024, 4096])
                val = f"k{k:06d}-" + ("x" * (tam - 8))
                modelo[k] = val
                f.write(
                    json.dumps({"id": op_id, "op": "put", "key": k, "value": val}, separators=(",", ":"))
                    + "\n"
                )
                op_id += 1
            for _ in range(3000):
                k = rng.randint(1, 10000)
                tam = rng.choice([64, 512, 2048, 4096])
                val = f"upd{k:06d}-" + ("y" * (tam - 10))
                modelo[k] = val
                f.write(
                    json.dumps({"id": op_id, "op": "put", "key": k, "value": val}, separators=(",", ":"))
                    + "\n"
                )
                op_id += 1
            chaves_removidas = list(range(1, 2001))
            for k in chaves_removidas:
                modelo.pop(k, None)
                f.write(json.dumps({"id": op_id, "op": "delete", "key": k}, separators=(",", ":")) + "\n")
                op_id += 1
            f.write(json.dumps({"id": op_id, "op": "verify"}, separators=(",", ":")) + "\n")
            op_id += 1

        t2_a, ram2_a = executar_com_metricas(cmd_base, dir_w2, in_w2_a, out_w2_a)
        tam_w2_a = tamanhos_arquivos(dir_w2)

        # Fase 2 (apos reinicializacao): 1.000 reinsercoes + 4.000 GETs (ativos e removidos) + VERIFY
        esperados_f2: dict[int, dict] = {}
        with in_w2_b.open("w", encoding="utf-8", newline="\n") as f:
            for k in range(1, 1001):
                val = f"reins{k:06d}-" + ("r" * 1012)
                modelo[k] = val
                f.write(
                    json.dumps({"id": op_id, "op": "put", "key": k, "value": val}, separators=(",", ":"))
                    + "\n"
                )
                esperados_f2[op_id] = {"id": op_id, "status": "ok"}
                op_id += 1
            for _ in range(4000):
                k = rng.randint(1, 10000)
                f.write(json.dumps({"id": op_id, "op": "get", "key": k}, separators=(",", ":")) + "\n")
                if k in modelo:
                    esperados_f2[op_id] = {"id": op_id, "status": "ok", "value": modelo[k]}
                else:
                    esperados_f2[op_id] = {"id": op_id, "status": "not_found"}
                op_id += 1
            f.write(json.dumps({"id": op_id, "op": "verify"}, separators=(",", ":")) + "\n")
            esperados_f2[op_id] = {"id": op_id, "status": "ok"}
            op_id += 1

        t2_b, ram2_b = executar_com_metricas(cmd_base, dir_w2, in_w2_b, out_w2_b)
        tam_w2_b = tamanhos_arquivos(dir_w2)

        # Confere 100% das respostas da fase 1 e fase 2
        res_f1 = [json.loads(l) for l in out_w2_a.read_text(encoding="utf-8").splitlines() if l.strip()]
        assert len(res_f1) == 15001 and all(r["status"] == "ok" for r in res_f1)
        res_f2 = [json.loads(l) for l in out_w2_b.read_text(encoding="utf-8").splitlines() if l.strip()]
        assert len(res_f2) == len(esperados_f2)
        for r in res_f2:
            assert r == esperados_f2[r["id"]]

        dados_vivos_bytes = sum(len(v.encode("utf-8")) for v in modelo.values())

        resumo = {
            "workload_1_publico": {
                "fase1_ops": 8,
                "fase1_tempo_ms": round(t1_a * 1000, 2),
                "fase1_pico_ram_mb": round((ram1_a or 0) / (1024 * 1024), 2),
                "fase2_ops": 5,
                "fase2_tempo_ms": round(t1_b * 1000, 2),
                "fase2_pico_ram_mb": round((ram1_b or 0) / (1024 * 1024), 2),
                "arquivos_bytes": tam_w1,
                "chaves_ativas_final": 2,
            },
            "workload_2_sintetico": {
                "fase1_ops": 15001,
                "fase1_tempo_s": round(t2_a, 3),
                "fase1_ops_por_s": round(15001 / t2_a, 1),
                "fase1_pico_ram_mb": round((ram2_a or 0) / (1024 * 1024), 2),
                "fase1_arquivos_bytes": tam_w2_a,
                "fase2_ops": 5001,
                "fase2_tempo_s": round(t2_b, 3),
                "fase2_ops_por_s": round(5001 / t2_b, 1),
                "fase2_pico_ram_mb": round((ram2_b or 0) / (1024 * 1024), 2),
                "fase2_arquivos_bytes": tam_w2_b,
                "chaves_ativas_final": len(modelo),
                "fator_carga_final": round(len(modelo) / 24593, 4),
                "dados_vivos_bytes": dados_vivos_bytes,
                "amplificacao_espaco_valores": round(tam_w2_b["valores.dat"] / dados_vivos_bytes, 2),
            },
        }
        print(json.dumps(resumo, indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
