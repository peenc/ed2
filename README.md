# Motor de Armazenamento Persistente (ED2)

Implementação de um motor de armazenamento persistente chave-valor em memória secundária para a disciplina de Estruturas de Dados II (UFRRJ).

## Integrantes do grupo

- Allan Sette da Silva
- Mayara Silva
- Pedro Nunes Cardoso

## Linguagem, pré-requisitos e dependências

- **Linguagem e padrão:** C++17 (`-std=c++17`)
- **Dependências externas:** nenhuma (apenas biblioteca padrão do C++17)
- **Pré-requisitos no Linux (ambiente de referência):**
  - `bash`
  - `g++` (GCC >= 7) ou `clang++` (Clang >= 6)
  - `python3` (Python >= 3.10, para executar os testes em `tests/` e o `scripts/check_results.py` da disciplina)

## Estrutura do projeto

- `README.md`: instruções de execução, testes, arquitetura e limitações
- `run.sh`: script de compilação e execução conforme contrato da disciplina
- `src/`: código-fonte em C++17 (`principal.cpp`, `json_linhas.hpp/.cpp`, `motor_armazenamento.hpp/.cpp`)
- `tests/`: testes e benchmarks criados pelo grupo (`executar_testes.py`, `executar_benchmarks.py`)
- `report.pdf`: relatório técnico

## Compilação e execução (`run.sh`)

```bash
chmod +x run.sh
./run.sh --data-dir CAMINHO_DADOS --input CAMINHO_ENTRADA.jsonl --output CAMINHO_SAIDA.jsonl
```

Na primeira execução no Linux, o `run.sh` compila o projeto automaticamente em `build/motor_armazenamento` com:

```bash
g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic \
    src/json_linhas.cpp src/motor_armazenamento.cpp src/principal.cpp \
    -o build/motor_armazenamento
```

Caso `g++` não esteja disponível, o script utiliza `clang++`. Nas execuções seguintes, o binário compilado é reutilizado. O diretório informado em `--data-dir` é criado automaticamente quando não existe e preservado entre execuções.

## Validação pública

Com os arquivos públicos da disciplina disponíveis:

```bash
./run.sh --data-dir ./data-publica --input workloads/public/persistence-setup.jsonl --output setup-results.jsonl
python3 scripts/check_results.py workloads/public/persistence-setup.expected.jsonl setup-results.jsonl

./run.sh --data-dir ./data-publica --input workloads/public/persistence-restart.jsonl --output restart-results.jsonl
python3 scripts/check_results.py workloads/public/persistence-restart.expected.jsonl restart-results.jsonl
```

## Execução dos testes do grupo

```bash
python3 tests/executar_testes.py
```

Para reproduzir os dois workloads medidos no relatório:

```bash
python3 tests/executar_benchmarks.py
```

A suíte `tests/executar_testes.py` valida persistência após reinicialização, limites de `uint64`, valores variáveis e UTF-8, colisões com reaproveitamento de nós livres, detecção de corrupção pelo `VERIFY`, tratamento de entradas JSON inválidas e 3.000 operações aleatórias entre múltiplos processos.

## Arquitetura adotada

O motor implementa uma **Tabela Hash em Disco com Encadeamento Exterior** utilizando o **Método da Divisão** (`chave % m`, com `m = 24.593`, primo distante de potências de 2), combinado a um arquivo *append-only* para valores de tamanho variável.

O conjunto de chaves e valores não é mantido em RAM: a cada operação, o motor posiciona o cursor diretamente no disco (`seek`), percorre apenas a lista encadeada do compartimento correspondente e lê o valor sob demanda.

## Formato dos arquivos persistentes

Dentro de `--data-dir`, são mantidos três arquivos binários gravados campo a campo (sem *padding* de `struct`), protegidos por assinatura, versão e soma de verificação polinomial simples (base 31):

- **`tab_hash.dat` (196.796 bytes fixos):** cabeçalho de 52 bytes (`assinatura`, `versao`, `num_compartimentos`, `chaves_ativas`, `total_nos`, `cabeca_livres`, `total_livres`, `verificacao`) seguido pelo vetor de 24.593 ponteiros `int64` (`-1` indica lista vazia).
- **`nos.dat`:** cabeçalho de 16 bytes seguido por nós fixos de 37 bytes (`estado` `OCUPADO`/`LIBERADO`, `chave`, `prox`, `deslocamento_valor`, `tamanho_valor`, `verificacao_valor`, `verificacao_no`). Nós removidos no `DELETE` entram em uma lista de nós livres (`cabeca_livres`) e são reutilizados em novas inserções.
- **`valores.dat`:** cabeçalho de 12 bytes seguido por registros sequenciais de tamanho variável (`chave`, `tamanho`, `verificacao`, bytes UTF-8). Sobrescritas gravam o novo valor ao final e atualizam o ponteiro do nó correspondente.

## Limitações conhecidas

- **Espaço morto em `valores.dat`:** sobrescritas e remoções não apagam fisicamente valores antigos no arquivo *append-only*, gerando amplificação de espaço até uma eventual compactação offline.
- **Número fixo de compartimentos (`m = 24.593`):** para volumes muito altos de chaves, o fator de carga cresce linearmente; uma evolução natural seria adotar dispersão dinâmica (como dispersão linear).
- **Sem ordenação de chaves:** tabelas hash não suportam consultas por intervalo (`SCAN`) de forma eficiente.
- **Sem recuperação após falhas abruptas:** o motor não implementa *crash recovery* (como WAL), pois não é requisito desta edição.
