#ifndef MOTOR_ARMAZENAMENTO_HPP
#define MOTOR_ARMAZENAMENTO_HPP

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace armazenamento {

// Numero primo longe de potencias de 2 (entre 2^14 = 16384 e 2^15 = 32768),
// seguindo a recomendacao da Aula 6 (Metodo da Divisao).
constexpr uint32_t NUM_COMPARTIMENTOS_PADRAO = 24593u;
constexpr int64_t PONTEIRO_NULO = -1;

enum class EstadoNo : uint8_t {
    LIBERADO = 0,
    OCUPADO = 1
};

enum class ResultadoBusca {
    ENCONTRADO,
    NAO_ENCONTRADO,
    ERRO
};

struct CabecalhoTabelaHash {
    uint32_t versao = 1;
    uint32_t num_compartimentos = NUM_COMPARTIMENTOS_PADRAO;
    uint64_t chaves_ativas = 0;
    uint64_t total_nos = 0;
    int64_t cabeca_livres = PONTEIRO_NULO;
    uint64_t total_livres = 0;
};

struct NoLista {
    EstadoNo estado = EstadoNo::LIBERADO;
    uint64_t chave = 0;
    int64_t prox = PONTEIRO_NULO;
    uint64_t deslocamento_valor = 0;
    uint32_t tamanho_valor = 0;
    uint32_t verificacao_valor = 0;
};

// Motor de armazenamento persistente chave-valor em memoria secundaria.
// Arquitetura baseada na Aula 1 (arquivos binarios) e Aula 6 (Tabela Hash em
// disco com Encadeamento Exterior):
//   - tab_hash.dat : cabecalho + vetor de m ponteiros (int64, -1 = vazio)
//   - nos.dat      : cabecalho + nos de tamanho fixo (37 bytes) das listas encadeadas
//   - valores.dat  : cabecalho + valores de tamanho variavel gravados sequencialmente
class MotorArmazenamento {
public:
    MotorArmazenamento() = default;
    ~MotorArmazenamento();

    MotorArmazenamento(const MotorArmazenamento&) = delete;
    MotorArmazenamento& operator=(const MotorArmazenamento&) = delete;

    bool abrir(const std::filesystem::path& diretorio_dados,
               std::string& mensagem_erro,
               uint32_t num_compartimentos_inicial = NUM_COMPARTIMENTOS_PADRAO);

    bool fechar(std::string& mensagem_erro);

    bool inserir_ou_atualizar(uint64_t chave,
                              const std::string& valor,
                              std::string& mensagem_erro);

    ResultadoBusca buscar(uint64_t chave,
                          std::string& valor_saida,
                          std::string& mensagem_erro);

    bool remover(uint64_t chave, std::string& mensagem_erro);

    bool verificar_integridade(std::string& mensagem_erro);

    // Metodo da Divisao (Aula 6): h(chave) = chave mod m.
    static uint32_t calcular_compartimento(uint64_t chave, uint32_t num_compartimentos);

private:
    std::filesystem::path diretorio_dados_;
    std::filesystem::path caminho_tab_hash_;
    std::filesystem::path caminho_nos_;
    std::filesystem::path caminho_valores_;

    std::fstream arq_tab_hash_;
    std::fstream arq_nos_;
    std::fstream arq_valores_;

    CabecalhoTabelaHash cabecalho_{};
    uint64_t tamanho_valores_ = 0;
    bool aberto_ = false;
    bool corrompido_ = false;
    std::string motivo_corrupcao_;

    bool inicializar_arquivos(uint32_t num_compartimentos, std::string& erro);
    bool abrir_arquivos_existentes(std::string& erro);

    bool gravar_cabecalho_tabela(std::string& erro);
    bool ler_e_validar_cabecalho_tabela(CabecalhoTabelaHash& cab, std::string& erro);
    bool validar_cabecalho_nos(std::string& erro);
    bool validar_cabecalho_valores(std::string& erro);

    bool ler_ponteiro_compartimento(uint32_t compartimento, int64_t& ponteiro, std::string& erro);
    bool gravar_ponteiro_compartimento(uint32_t compartimento, int64_t ponteiro, std::string& erro);

    bool ler_no(int64_t indice_no, NoLista& no, std::string& erro);
    bool gravar_no(int64_t indice_no, const NoLista& no, std::string& erro);

    bool alocar_no(int64_t& indice_alocado, std::string& erro);
    bool liberar_no(int64_t indice_no, std::string& erro);

    bool anexar_valor(uint64_t chave,
                      const std::string& valor,
                      uint64_t& deslocamento_saida,
                      uint32_t& verificacao_saida,
                      std::string& erro);

    bool ler_valor(uint64_t chave_esperada,
                   uint64_t deslocamento,
                   uint32_t tamanho_esperado,
                   uint32_t verificacao_esperada,
                   std::string& valor_saida,
                   std::string& erro);

    bool validar_valor_em_blocos(uint64_t chave_esperada,
                                 uint64_t deslocamento,
                                 uint32_t tamanho_esperado,
                                 uint32_t verificacao_esperada,
                                 uint64_t tamanho_arquivo_valores,
                                 std::string& erro);

    bool garantir_saudavel(std::string& erro) const;
};

}  // namespace armazenamento

#endif  // MOTOR_ARMAZENAMENTO_HPP
