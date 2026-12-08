# Motor de Armazenamento Persistente — ED2

Motor chave-valor persistente em memória secundária (Estruturas de Dados II — UFRRJ).

- **Repositório GitHub:** https://github.com/peenc/ed2
- **Link da apresentação:** https://www.youtube.com/watch?v=OqQr0WRkzVU
- **Integrantes:** Allan Sette da Silva, Mayara Silva, Pedro Nunes Cardoso

## Pré-requisitos

- **Linguagem:** C++17 (`-std=c++17`)
- **Dependências externas:** nenhuma (apenas biblioteca padrão do C++17)
- **Ambiente Linux:** `bash`, `g++` (>= 7) ou `clang++` (>= 6), e `python3` (>= 3.10, para os testes)

## Como executar

```bash
chmod +x run.sh
./run.sh --data-dir CAMINHO_DADOS --input CAMINHO_ENTRADA.jsonl --output CAMINHO_SAIDA.jsonl
```

Na primeira execução, o `run.sh` compila automaticamente `src/*.cpp` em `build/motor_armazenamento` usando `g++ -std=c++17 -O2` (ou `clang++` como alternativa) e reutiliza o binário nas execuções seguintes. O diretório `--data-dir` é criado automaticamente se não existir e preservado entre execuções.

## Testes

**Testes do grupo:**
```bash
python3 tests/executar_testes.py
python3 tests/executar_benchmarks.py
```

**Validação com o workload público da disciplina:**
```bash
./run.sh --data-dir ./data-publica --input workloads/public/persistence-setup.jsonl --output setup-results.jsonl
python3 scripts/check_results.py workloads/public/persistence-setup.expected.jsonl setup-results.jsonl

./run.sh --data-dir ./data-publica --input workloads/public/persistence-restart.jsonl --output restart-results.jsonl
python3 scripts/check_results.py workloads/public/persistence-restart.expected.jsonl restart-results.jsonl
```

## Arquitetura e formato dos arquivos

O motor utiliza uma **Tabela Hash em Disco com Encadeamento Exterior** (`chave % 24593`) e um arquivo *append-only* para valores de tamanho variável. Os dados não ficam mantidos em RAM: cada operação acessa diretamente o disco via `seek`.

Em `--data-dir`, são mantidos três arquivos binários (gravados campo a campo, com assinatura, versão e soma de verificação):

- `tab_hash.dat` (196.796 B fixos): cabeçalho (52 B) + 24.593 ponteiros `int64` (`-1` = vazio) apontando para o início de cada lista em `nos.dat`.
- `nos.dat`: cabeçalho (16 B) + nós fixos de 37 B (`estado` `OCUPADO`/`LIBERADO`, `chave`, `prox`, deslocamento e tamanho do valor, verificações). Nós removidos são reaproveitados por uma lista livre (`cabeca_livres`).
- `valores.dat`: cabeçalho (12 B) + registros variáveis (`chave`, `tamanho`, verificação, bytes UTF-8) gravados ao final do arquivo.

## Limitações conhecidas

- **Espaço morto em `valores.dat`:** sobrescritas e remoções deixam registros antigos inativos até uma eventual compactação.
- **Número fixo de compartimentos (`24.593`):** sem redimensionamento dinâmico (ex.: dispersão linear) para volumes muito grandes.
- **Sem ordenação de chaves:** não há suporte eficiente a consultas por intervalo (`SCAN`).
- **Sem *crash recovery*:** não implementa WAL para recuperação após quedas abruptas (fora do escopo desta edição).
