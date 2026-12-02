#include "motor_armazenamento.hpp"

#include <cstring>
#include <limits>
#include <unordered_set>
#include <vector>

namespace armazenamento {
namespace {

constexpr char ASSINATURA_TAB_HASH[8] = {'E', 'D', '2', 'H', 'A', 'S', 'H', '1'};
constexpr char ASSINATURA_NOS[8]      = {'E', 'D', '2', 'N', 'O', 'S', '0', '1'};
constexpr char ASSINATURA_VALORES[8]  = {'E', 'D', '2', 'V', 'A', 'L', '0', '1'};

constexpr uint32_t VERSAO_FORMATO = 1u;

// Tamanhos fixos em bytes (soma exata dos campos gravados um a um, sem padding).
constexpr uint64_t TAM_CABECALHO_TABELA  = 52u;  
constexpr uint64_t TAM_CABECALHO_NOS     = 16u;  
constexpr uint64_t TAM_CABECALHO_VALORES = 12u;  
constexpr uint64_t TAM_NO_BINARIO        = 37u;  
constexpr uint64_t TAM_CABECALHO_VALOR   = 16u;  

// Funcoes auxiliares para gravar e ler campos individuais.
template <typename T>
bool escrever_campo(std::fstream& arq, const T& valor) {
    arq.write(reinterpret_cast<const char*>(&valor), sizeof(T));
    return static_cast<bool>(arq);
}

template <typename T>
bool ler_campo(std::fstream& arq, T& valor) {
    arq.read(reinterpret_cast<char*>(&valor), sizeof(T));
    return static_cast<std::size_t>(arq.gcount()) == sizeof(T);
}

bool posicionar_leitura(std::fstream& arq, uint64_t deslocamento) {
    arq.clear();
    arq.seekg(static_cast<std::streamoff>(deslocamento), std::ios::beg);
    return static_cast<bool>(arq);
}

bool posicionar_escrita(std::fstream& arq, uint64_t deslocamento) {
    arq.clear();
    arq.seekp(static_cast<std::streamoff>(deslocamento), std::ios::beg);
    return static_cast<bool>(arq);
}

bool obter_tamanho_arquivo(std::fstream& arq, uint64_t& tamanho) {
    arq.clear();
    arq.seekg(0, std::ios::end);
    if (!arq) return false;
    std::streampos fim = arq.tellg();
    if (fim < 0) return false;
    tamanho = static_cast<uint64_t>(fim);
    return true;
}

// Soma de verificacao simples para detectar alteracao acidental de bytes.
uint32_t atualizar_verificacao(uint32_t soma, const void* dados, std::size_t tamanho) {
    const auto* bytes = static_cast<const uint8_t*>(dados);
    for (std::size_t i = 0; i < tamanho; ++i) {
        soma = soma * 31u + bytes[i];
    }
    return soma;
}

template <typename T>
uint32_t misturar_campo(uint32_t soma, const T& valor) {
    return atualizar_verificacao(soma, &valor, sizeof(T));
}

uint32_t verificacao_cabecalho(const CabecalhoTabelaHash& cab) {
    uint32_t soma = 7u;
    soma = atualizar_verificacao(soma, ASSINATURA_TAB_HASH, 8u);
    soma = misturar_campo(soma, cab.versao);
    soma = misturar_campo(soma, cab.num_compartimentos);
    soma = misturar_campo(soma, cab.chaves_ativas);
    soma = misturar_campo(soma, cab.total_nos);
    soma = misturar_campo(soma, cab.cabeca_livres);
    soma = misturar_campo(soma, cab.total_livres);
    return soma;
}

uint32_t verificacao_no(const NoLista& no) {
    uint32_t soma = 7u;
    uint8_t est = static_cast<uint8_t>(no.estado);
    soma = misturar_campo(soma, est);
    soma = misturar_campo(soma, no.chave);
    soma = misturar_campo(soma, no.prox);
    soma = misturar_campo(soma, no.deslocamento_valor);
    soma = misturar_campo(soma, no.tamanho_valor);
    soma = misturar_campo(soma, no.verificacao_valor);
    return soma;
}

}  // namespace

MotorArmazenamento::~MotorArmazenamento() {
    std::string erro_ignorado;
    fechar(erro_ignorado);
}

uint32_t MotorArmazenamento::calcular_compartimento(uint64_t chave, uint32_t num_compartimentos) {
    return static_cast<uint32_t>(chave % static_cast<uint64_t>(num_compartimentos));
}

bool MotorArmazenamento::abrir(const std::filesystem::path& diretorio_dados,
                               std::string& mensagem_erro,
                               uint32_t num_compartimentos_inicial) {
    if (aberto_) {
        std::string erro_fechar;
        fechar(erro_fechar);
    }

    if (num_compartimentos_inicial == 0u) {
        mensagem_erro = "Numero de compartimentos deve ser maior que zero.";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(diretorio_dados, ec);
    if (ec) {
        mensagem_erro = "Nao foi possivel criar o diretorio de dados: " + ec.message();
        return false;
    }

    diretorio_dados_ = diretorio_dados;
    caminho_tab_hash_ = diretorio_dados_ / "tab_hash.dat";
    caminho_nos_ = diretorio_dados_ / "nos.dat";
    caminho_valores_ = diretorio_dados_ / "valores.dat";

    corrompido_ = false;
    motivo_corrupcao_.clear();

    const bool existe_tab = std::filesystem::exists(caminho_tab_hash_, ec);
    const bool existe_nos = std::filesystem::exists(caminho_nos_, ec);
    const bool existe_val = std::filesystem::exists(caminho_valores_, ec);

    if (!existe_tab && !existe_nos && !existe_val) {
        if (!inicializar_arquivos(num_compartimentos_inicial, mensagem_erro)) {
            return false;
        }
        aberto_ = true;
        return true;
    }

    if (!(existe_tab && existe_nos && existe_val)) {
        corrompido_ = true;
        motivo_corrupcao_ =
            "Diretorio de dados incompleto: faltam arquivos persistentes (tab_hash.dat, nos.dat ou valores.dat).";
        aberto_ = true;
        return true;
    }

    std::string erro_abertura;
    if (!abrir_arquivos_existentes(erro_abertura)) {
        corrompido_ = true;
        motivo_corrupcao_ = erro_abertura;
        aberto_ = true;
        return true;
    }

    aberto_ = true;
    return true;
}

bool MotorArmazenamento::inicializar_arquivos(uint32_t num_compartimentos, std::string& erro) {
    // Cria os tres arquivos vazios e reabre para leitura e escrita binaria.
    {
        std::ofstream f1(caminho_tab_hash_, std::ios::binary | std::ios::trunc);
        std::ofstream f2(caminho_nos_, std::ios::binary | std::ios::trunc);
        std::ofstream f3(caminho_valores_, std::ios::binary | std::ios::trunc);
        if (!f1 || !f2 || !f3) {
            erro = "Falha ao criar arquivos persistentes em disco.";
            return false;
        }
    }

    const auto modo = std::ios::binary | std::ios::in | std::ios::out;
    arq_tab_hash_.open(caminho_tab_hash_, modo);
    arq_nos_.open(caminho_nos_, modo);
    arq_valores_.open(caminho_valores_, modo);
    if (!arq_tab_hash_ || !arq_nos_ || !arq_valores_) {
        erro = "Falha ao abrir arquivos persistentes recem-criados.";
        return false;
    }

    // 1. Grava cabecalho e inicializa todos os m compartimentos com -1 (PONTEIRO_NULO).
    cabecalho_ = CabecalhoTabelaHash{};
    cabecalho_.versao = VERSAO_FORMATO;
    cabecalho_.num_compartimentos = num_compartimentos;

    if (!gravar_cabecalho_tabela(erro)) return false;

    if (!posicionar_escrita(arq_tab_hash_, TAM_CABECALHO_TABELA)) {
        erro = "Falha ao posicionar escrita em tab_hash.dat.";
        return false;
    }
    std::vector<int64_t> bloco_nulo(512, PONTEIRO_NULO);
    uint64_t restantes = num_compartimentos;
    while (restantes > 0) {
        std::size_t lote = static_cast<std::size_t>(restantes < 512 ? restantes : 512);
        arq_tab_hash_.write(reinterpret_cast<const char*>(bloco_nulo.data()),
                            static_cast<std::streamsize>(lote * sizeof(int64_t)));
        if (!arq_tab_hash_) {
            erro = "Falha ao inicializar compartimentos em tab_hash.dat.";
            return false;
        }
        restantes -= lote;
    }

    // 2. Grava cabecalho de nos.dat.
    uint32_t tam_no = static_cast<uint32_t>(TAM_NO_BINARIO);
    if (!posicionar_escrita(arq_nos_, 0u) ||
        !arq_nos_.write(ASSINATURA_NOS, 8) ||
        !escrever_campo(arq_nos_, VERSAO_FORMATO) ||
        !escrever_campo(arq_nos_, tam_no)) {
        erro = "Falha ao gravar cabecalho de nos.dat.";
        return false;
    }

    // 3. Grava cabecalho de valores.dat.
    if (!posicionar_escrita(arq_valores_, 0u) ||
        !arq_valores_.write(ASSINATURA_VALORES, 8) ||
        !escrever_campo(arq_valores_, VERSAO_FORMATO)) {
        erro = "Falha ao gravar cabecalho de valores.dat.";
        return false;
    }

    tamanho_valores_ = TAM_CABECALHO_VALORES;
    arq_tab_hash_.flush();
    arq_nos_.flush();
    arq_valores_.flush();
    if (!arq_tab_hash_ || !arq_nos_ || !arq_valores_) {
        erro = "Falha ao sincronizar arquivos iniciais em disco.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::abrir_arquivos_existentes(std::string& erro) {
    const auto modo = std::ios::binary | std::ios::in | std::ios::out;
    arq_tab_hash_.open(caminho_tab_hash_, modo);
    arq_nos_.open(caminho_nos_, modo);
    arq_valores_.open(caminho_valores_, modo);
    if (!arq_tab_hash_ || !arq_nos_ || !arq_valores_) {
        erro = "Falha ao abrir arquivos persistentes existentes.";
        return false;
    }

    if (!ler_e_validar_cabecalho_tabela(cabecalho_, erro) ||
        !validar_cabecalho_nos(erro) ||
        !validar_cabecalho_valores(erro)) {
        return false;
    }

    uint64_t tam_tab = 0, tam_nos = 0;
    if (!obter_tamanho_arquivo(arq_tab_hash_, tam_tab) ||
        !obter_tamanho_arquivo(arq_nos_, tam_nos) ||
        !obter_tamanho_arquivo(arq_valores_, tamanho_valores_)) {
        erro = "Falha ao consultar tamanho dos arquivos persistentes.";
        return false;
    }

    if (tam_tab != TAM_CABECALHO_TABELA + static_cast<uint64_t>(cabecalho_.num_compartimentos) * 8u) {
        erro = "Tamanho invalido em tab_hash.dat.";
        return false;
    }
    if (tam_nos != TAM_CABECALHO_NOS + cabecalho_.total_nos * TAM_NO_BINARIO) {
        erro = "Tamanho invalido em nos.dat.";
        return false;
    }
    if (tamanho_valores_ < TAM_CABECALHO_VALORES) {
        erro = "Arquivo valores.dat truncado.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::fechar(std::string& mensagem_erro) {
    if (!aberto_) return true;

    bool ok = true;
    if (!corrompido_) {
        if (!gravar_cabecalho_tabela(mensagem_erro)) ok = false;
        arq_tab_hash_.flush();
        arq_nos_.flush();
        arq_valores_.flush();
        if (!arq_tab_hash_ || !arq_nos_ || !arq_valores_) {
            if (mensagem_erro.empty()) mensagem_erro = "Erro ao descarregar buffers no fechamento.";
            ok = false;
        }
    }

    if (arq_tab_hash_.is_open()) arq_tab_hash_.close();
    if (arq_nos_.is_open()) arq_nos_.close();
    if (arq_valores_.is_open()) arq_valores_.close();

    aberto_ = false;
    return ok;
}

bool MotorArmazenamento::garantir_saudavel(std::string& erro) const {
    if (!aberto_) {
        erro = "Motor de armazenamento nao esta aberto.";
        return false;
    }
    if (corrompido_) {
        erro = "Arquivos persistentes corrompidos ou inconsistentes: " + motivo_corrupcao_;
        return false;
    }
    return true;
}

bool MotorArmazenamento::gravar_cabecalho_tabela(std::string& erro) {
    uint32_t verif = verificacao_cabecalho(cabecalho_);
    if (!posicionar_escrita(arq_tab_hash_, 0u) ||
        !arq_tab_hash_.write(ASSINATURA_TAB_HASH, 8) ||
        !escrever_campo(arq_tab_hash_, cabecalho_.versao) ||
        !escrever_campo(arq_tab_hash_, cabecalho_.num_compartimentos) ||
        !escrever_campo(arq_tab_hash_, cabecalho_.chaves_ativas) ||
        !escrever_campo(arq_tab_hash_, cabecalho_.total_nos) ||
        !escrever_campo(arq_tab_hash_, cabecalho_.cabeca_livres) ||
        !escrever_campo(arq_tab_hash_, cabecalho_.total_livres) ||
        !escrever_campo(arq_tab_hash_, verif)) {
        erro = "Falha ao gravar cabecalho de tab_hash.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::ler_e_validar_cabecalho_tabela(CabecalhoTabelaHash& cab,
                                                        std::string& erro) {
    char assinatura[8]{};
    uint32_t verif_lida = 0;

    if (!posicionar_leitura(arq_tab_hash_, 0u) ||
        !arq_tab_hash_.read(assinatura, 8) ||
        !ler_campo(arq_tab_hash_, cab.versao) ||
        !ler_campo(arq_tab_hash_, cab.num_compartimentos) ||
        !ler_campo(arq_tab_hash_, cab.chaves_ativas) ||
        !ler_campo(arq_tab_hash_, cab.total_nos) ||
        !ler_campo(arq_tab_hash_, cab.cabeca_livres) ||
        !ler_campo(arq_tab_hash_, cab.total_livres) ||
        !ler_campo(arq_tab_hash_, verif_lida)) {
        erro = "Falha ao ler cabecalho de tab_hash.dat.";
        return false;
    }

    if (std::memcmp(assinatura, ASSINATURA_TAB_HASH, 8) != 0) {
        erro = "Assinatura invalida em tab_hash.dat.";
        return false;
    }
    if (verif_lida != verificacao_cabecalho(cab)) {
        erro = "Soma de verificacao invalida no cabecalho de tab_hash.dat.";
        return false;
    }
    if (cab.versao != VERSAO_FORMATO || cab.num_compartimentos == 0u ||
        cab.chaves_ativas + cab.total_livres != cab.total_nos) {
        erro = "Metadados inconsistentes no cabecalho de tab_hash.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::validar_cabecalho_nos(std::string& erro) {
    char assinatura[8]{};
    uint32_t versao = 0, tam_no = 0;
    if (!posicionar_leitura(arq_nos_, 0u) ||
        !arq_nos_.read(assinatura, 8) ||
        !ler_campo(arq_nos_, versao) ||
        !ler_campo(arq_nos_, tam_no)) {
        erro = "Falha ao ler cabecalho de nos.dat.";
        return false;
    }
    if (std::memcmp(assinatura, ASSINATURA_NOS, 8) != 0 ||
        versao != VERSAO_FORMATO || tam_no != TAM_NO_BINARIO) {
        erro = "Cabecalho invalido em nos.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::validar_cabecalho_valores(std::string& erro) {
    char assinatura[8]{};
    uint32_t versao = 0;
    if (!posicionar_leitura(arq_valores_, 0u) ||
        !arq_valores_.read(assinatura, 8) ||
        !ler_campo(arq_valores_, versao)) {
        erro = "Falha ao ler cabecalho de valores.dat.";
        return false;
    }
    if (std::memcmp(assinatura, ASSINATURA_VALORES, 8) != 0 || versao != VERSAO_FORMATO) {
        erro = "Cabecalho invalido em valores.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::ler_ponteiro_compartimento(uint32_t compartimento,
                                                    int64_t& ponteiro,
                                                    std::string& erro) {
    uint64_t desloc = TAM_CABECALHO_TABELA + static_cast<uint64_t>(compartimento) * sizeof(int64_t);
    if (!posicionar_leitura(arq_tab_hash_, desloc) || !ler_campo(arq_tab_hash_, ponteiro)) {
        erro = "Falha ao ler compartimento em tab_hash.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::gravar_ponteiro_compartimento(uint32_t compartimento,
                                                       int64_t ponteiro,
                                                       std::string& erro) {
    uint64_t desloc = TAM_CABECALHO_TABELA + static_cast<uint64_t>(compartimento) * sizeof(int64_t);
    if (!posicionar_escrita(arq_tab_hash_, desloc) || !escrever_campo(arq_tab_hash_, ponteiro)) {
        erro = "Falha ao gravar compartimento em tab_hash.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::ler_no(int64_t indice_no, NoLista& no, std::string& erro) {
    if (indice_no < 0 || static_cast<uint64_t>(indice_no) >= cabecalho_.total_nos) {
        erro = "Ponteiro de no fora dos limites em nos.dat.";
        return false;
    }

    uint64_t desloc = TAM_CABECALHO_NOS + static_cast<uint64_t>(indice_no) * TAM_NO_BINARIO;
    uint8_t est_bruto = 0;
    uint32_t verif_lida = 0;

    if (!posicionar_leitura(arq_nos_, desloc) ||
        !ler_campo(arq_nos_, est_bruto) ||
        !ler_campo(arq_nos_, no.chave) ||
        !ler_campo(arq_nos_, no.prox) ||
        !ler_campo(arq_nos_, no.deslocamento_valor) ||
        !ler_campo(arq_nos_, no.tamanho_valor) ||
        !ler_campo(arq_nos_, no.verificacao_valor) ||
        !ler_campo(arq_nos_, verif_lida)) {
        erro = "Falha ao ler no em nos.dat.";
        return false;
    }

    if (est_bruto != static_cast<uint8_t>(EstadoNo::LIBERADO) &&
        est_bruto != static_cast<uint8_t>(EstadoNo::OCUPADO)) {
        erro = "Estado de no invalido em nos.dat.";
        return false;
    }

    no.estado = static_cast<EstadoNo>(est_bruto);
    if (verif_lida != verificacao_no(no)) {
        erro = "Corrupcao detectada no no " + std::to_string(indice_no) + " de nos.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::gravar_no(int64_t indice_no, const NoLista& no, std::string& erro) {
    if (indice_no < 0) {
        erro = "Indice negativo ao gravar no.";
        return false;
    }

    uint64_t desloc = TAM_CABECALHO_NOS + static_cast<uint64_t>(indice_no) * TAM_NO_BINARIO;
    uint8_t est_bruto = static_cast<uint8_t>(no.estado);
    uint32_t verif = verificacao_no(no);

    if (!posicionar_escrita(arq_nos_, desloc) ||
        !escrever_campo(arq_nos_, est_bruto) ||
        !escrever_campo(arq_nos_, no.chave) ||
        !escrever_campo(arq_nos_, no.prox) ||
        !escrever_campo(arq_nos_, no.deslocamento_valor) ||
        !escrever_campo(arq_nos_, no.tamanho_valor) ||
        !escrever_campo(arq_nos_, no.verificacao_valor) ||
        !escrever_campo(arq_nos_, verif)) {
        erro = "Falha ao gravar no em nos.dat.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::alocar_no(int64_t& indice_alocado, std::string& erro) {
    // Se houver no liberado na pilha livre, reaproveita em O(1).
    if (cabecalho_.cabeca_livres != PONTEIRO_NULO) {
        int64_t indice_livre = cabecalho_.cabeca_livres;
        NoLista no_livre{};
        if (!ler_no(indice_livre, no_livre, erro)) return false;
        if (no_livre.estado != EstadoNo::LIBERADO || cabecalho_.total_livres == 0) {
            erro = "Inconsistencia na lista de nos livres.";
            return false;
        }
        cabecalho_.cabeca_livres = no_livre.prox;
        cabecalho_.total_livres--;
        indice_alocado = indice_livre;
        return true;
    }

    // Caso contrario, aloca novo slot no final de nos.dat.
    indice_alocado = static_cast<int64_t>(cabecalho_.total_nos);
    cabecalho_.total_nos++;
    return true;
}

bool MotorArmazenamento::liberar_no(int64_t indice_no, std::string& erro) {
    NoLista no_livre{};
    no_livre.estado = EstadoNo::LIBERADO;
    no_livre.prox = cabecalho_.cabeca_livres;

    if (!gravar_no(indice_no, no_livre, erro)) return false;
    cabecalho_.cabeca_livres = indice_no;
    cabecalho_.total_livres++;
    return true;
}

bool MotorArmazenamento::anexar_valor(uint64_t chave,
                                      const std::string& valor,
                                      uint64_t& deslocamento_saida,
                                      uint32_t& verificacao_saida,
                                      std::string& erro) {
    if (valor.size() > std::numeric_limits<uint32_t>::max()) {
        erro = "Valor excede o tamanho maximo suportado.";
        return false;
    }

    const uint32_t tamanho = static_cast<uint32_t>(valor.size());
    uint32_t verif = 7u;
    verif = misturar_campo(verif, chave);
    verif = misturar_campo(verif, tamanho);
    verif = atualizar_verificacao(verif, valor.data(), valor.size());

    const uint64_t desloc = tamanho_valores_;
    if (!posicionar_escrita(arq_valores_, desloc) ||
        !escrever_campo(arq_valores_, chave) ||
        !escrever_campo(arq_valores_, tamanho) ||
        !escrever_campo(arq_valores_, verif)) {
        erro = "Falha ao gravar cabecalho de valor em valores.dat.";
        return false;
    }

    if (tamanho > 0) {
        arq_valores_.write(valor.data(), static_cast<std::streamsize>(valor.size()));
        if (!arq_valores_) {
            erro = "Falha ao gravar dados do valor em valores.dat.";
            return false;
        }
    }

    tamanho_valores_ = desloc + TAM_CABECALHO_VALOR + static_cast<uint64_t>(tamanho);
    deslocamento_saida = desloc;
    verificacao_saida = verif;
    return true;
}

bool MotorArmazenamento::ler_valor(uint64_t chave_esperada,
                                   uint64_t deslocamento,
                                   uint32_t tamanho_esperado,
                                   uint32_t verificacao_esperada,
                                   std::string& valor_saida,
                                   std::string& erro) {
    if (deslocamento < TAM_CABECALHO_VALORES ||
        deslocamento + TAM_CABECALHO_VALOR + tamanho_esperado > tamanho_valores_) {
        erro = "Deslocamento de valor fora dos limites em valores.dat.";
        return false;
    }

    uint64_t chave_lida = 0;
    uint32_t tamanho_lido = 0, verif_lida = 0;
    if (!posicionar_leitura(arq_valores_, deslocamento) ||
        !ler_campo(arq_valores_, chave_lida) ||
        !ler_campo(arq_valores_, tamanho_lido) ||
        !ler_campo(arq_valores_, verif_lida)) {
        erro = "Falha ao ler cabecalho do valor em valores.dat.";
        return false;
    }

    if (chave_lida != chave_esperada || tamanho_lido != tamanho_esperado ||
        verif_lida != verificacao_esperada) {
        erro = "Metadados divergentes entre indice e valores.dat.";
        return false;
    }

    valor_saida.assign(tamanho_lido, '\0');
    if (tamanho_lido > 0) {
        arq_valores_.read(valor_saida.data(), static_cast<std::streamsize>(tamanho_lido));
        if (static_cast<std::size_t>(arq_valores_.gcount()) != tamanho_lido) {
            erro = "Falha ao ler dados do valor em valores.dat.";
            return false;
        }
    }

    uint32_t verif_calc = 7u;
    verif_calc = misturar_campo(verif_calc, chave_lida);
    verif_calc = misturar_campo(verif_calc, tamanho_lido);
    verif_calc = atualizar_verificacao(verif_calc, valor_saida.data(), valor_saida.size());
    if (verif_calc != verif_lida) {
        erro = "Corrupcao detectada em valores.dat: soma de verificacao nao confere.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::validar_valor_em_blocos(uint64_t chave_esperada,
                                                 uint64_t deslocamento,
                                                 uint32_t tamanho_esperado,
                                                 uint32_t verificacao_esperada,
                                                 uint64_t tamanho_arquivo_valores,
                                                 std::string& erro) {
    if (deslocamento < TAM_CABECALHO_VALORES ||
        deslocamento + TAM_CABECALHO_VALOR > tamanho_arquivo_valores ||
        static_cast<uint64_t>(tamanho_esperado) >
            tamanho_arquivo_valores - (deslocamento + TAM_CABECALHO_VALOR)) {
        erro = "Valor fora dos limites de valores.dat.";
        return false;
    }

    uint64_t chave_lida = 0;
    uint32_t tamanho_lido = 0, verif_lida = 0;
    if (!posicionar_leitura(arq_valores_, deslocamento) ||
        !ler_campo(arq_valores_, chave_lida) ||
        !ler_campo(arq_valores_, tamanho_lido) ||
        !ler_campo(arq_valores_, verif_lida)) {
        erro = "Falha ao ler cabecalho de valor durante VERIFY.";
        return false;
    }

    if (chave_lida != chave_esperada || tamanho_lido != tamanho_esperado ||
        verif_lida != verificacao_esperada) {
        erro = "Metadados divergentes em valores.dat durante VERIFY.";
        return false;
    }

    // Le o valor em pedacos de 64 KB para nao depender de RAM mesmo com valores grandes.
    uint32_t verif_calc = 7u;
    verif_calc = misturar_campo(verif_calc, chave_lida);
    verif_calc = misturar_campo(verif_calc, tamanho_lido);

    std::vector<char> bloco(65536);
    uint64_t restantes = tamanho_lido;
    while (restantes > 0) {
        std::size_t lote = static_cast<std::size_t>(restantes < bloco.size() ? restantes : bloco.size());
        arq_valores_.read(bloco.data(), static_cast<std::streamsize>(lote));
        if (static_cast<std::size_t>(arq_valores_.gcount()) != lote) {
            erro = "Falha ao ler dados de valor durante VERIFY.";
            return false;
        }
        verif_calc = atualizar_verificacao(verif_calc, bloco.data(), lote);
        restantes -= lote;
    }

    if (verif_calc != verif_lida) {
        erro = "Corrupcao detectada em valores.dat durante VERIFY.";
        return false;
    }
    return true;
}

bool MotorArmazenamento::inserir_ou_atualizar(uint64_t chave,
                                              const std::string& valor,
                                              std::string& mensagem_erro) {
    if (!garantir_saudavel(mensagem_erro)) return false;

    const uint32_t compartimento = calcular_compartimento(chave, cabecalho_.num_compartimentos);
    int64_t cabeca = PONTEIRO_NULO;
    if (!ler_ponteiro_compartimento(compartimento, cabeca, mensagem_erro)) return false;

    // 1. Anexa o novo valor no fim de valores.dat.
    uint64_t novo_deslocamento = 0;
    uint32_t nova_verificacao = 0;
    if (!anexar_valor(chave, valor, novo_deslocamento, nova_verificacao, mensagem_erro)) {
        return false;
    }

    // 2. Procura a chave na lista encadeada do compartimento.
    int64_t atual = cabeca;
    uint64_t passos = 0;
    while (atual != PONTEIRO_NULO) {
        if (++passos > cabecalho_.total_nos) {
            mensagem_erro = "Ciclo detectado na lista encadeada durante PUT.";
            return false;
        }
        NoLista no{};
        if (!ler_no(atual, no, mensagem_erro)) return false;
        if (no.estado != EstadoNo::OCUPADO) {
            mensagem_erro = "No LIBERADO encontrado na lista ativa durante PUT.";
            return false;
        }
        if (no.chave == chave) {
            // Sobrescrita: aponta o no existente para o novo valor.
            no.deslocamento_valor = novo_deslocamento;
            no.tamanho_valor = static_cast<uint32_t>(valor.size());
            no.verificacao_valor = nova_verificacao;
            return gravar_no(atual, no, mensagem_erro);
        }
        atual = no.prox;
    }

    // 3. Chave nova: aloca no (reaproveitando lista livre se houver) e insere no inicio da lista.
    int64_t novo_indice = PONTEIRO_NULO;
    if (!alocar_no(novo_indice, mensagem_erro)) return false;

    NoLista novo_no{};
    novo_no.estado = EstadoNo::OCUPADO;
    novo_no.chave = chave;
    novo_no.prox = cabeca;
    novo_no.deslocamento_valor = novo_deslocamento;
    novo_no.tamanho_valor = static_cast<uint32_t>(valor.size());
    novo_no.verificacao_valor = nova_verificacao;

    if (!gravar_no(novo_indice, novo_no, mensagem_erro)) return false;
    if (!gravar_ponteiro_compartimento(compartimento, novo_indice, mensagem_erro)) return false;

    cabecalho_.chaves_ativas++;
    return gravar_cabecalho_tabela(mensagem_erro);
}

ResultadoBusca MotorArmazenamento::buscar(uint64_t chave,
                                          std::string& valor_saida,
                                          std::string& mensagem_erro) {
    if (!garantir_saudavel(mensagem_erro)) return ResultadoBusca::ERRO;

    const uint32_t compartimento = calcular_compartimento(chave, cabecalho_.num_compartimentos);
    int64_t atual = PONTEIRO_NULO;
    if (!ler_ponteiro_compartimento(compartimento, atual, mensagem_erro)) {
        return ResultadoBusca::ERRO;
    }

    uint64_t passos = 0;
    while (atual != PONTEIRO_NULO) {
        if (++passos > cabecalho_.total_nos) {
            mensagem_erro = "Ciclo detectado na lista encadeada durante GET.";
            return ResultadoBusca::ERRO;
        }
        NoLista no{};
        if (!ler_no(atual, no, mensagem_erro)) return ResultadoBusca::ERRO;
        if (no.estado != EstadoNo::OCUPADO) {
            mensagem_erro = "No LIBERADO encontrado na lista ativa durante GET.";
            return ResultadoBusca::ERRO;
        }
        if (no.chave == chave) {
            if (!ler_valor(no.chave, no.deslocamento_valor, no.tamanho_valor,
                           no.verificacao_valor, valor_saida, mensagem_erro)) {
                return ResultadoBusca::ERRO;
            }
            return ResultadoBusca::ENCONTRADO;
        }
        atual = no.prox;
    }

    return ResultadoBusca::NAO_ENCONTRADO;
}

bool MotorArmazenamento::remover(uint64_t chave, std::string& mensagem_erro) {
    if (!garantir_saudavel(mensagem_erro)) return false;

    const uint32_t compartimento = calcular_compartimento(chave, cabecalho_.num_compartimentos);
    int64_t atual = PONTEIRO_NULO;
    if (!ler_ponteiro_compartimento(compartimento, atual, mensagem_erro)) return false;

    int64_t anterior_idx = PONTEIRO_NULO;
    NoLista anterior_no{};
    uint64_t passos = 0;

    while (atual != PONTEIRO_NULO) {
        if (++passos > cabecalho_.total_nos) {
            mensagem_erro = "Ciclo detectado na lista encadeada durante DELETE.";
            return false;
        }
        NoLista no{};
        if (!ler_no(atual, no, mensagem_erro)) return false;
        if (no.estado != EstadoNo::OCUPADO) {
            mensagem_erro = "No LIBERADO encontrado na lista ativa durante DELETE.";
            return false;
        }

        if (no.chave == chave) {
            // Desvincula o no da lista encadeada do compartimento.
            if (anterior_idx == PONTEIRO_NULO) {
                if (!gravar_ponteiro_compartimento(compartimento, no.prox, mensagem_erro)) {
                    return false;
                }
            } else {
                anterior_no.prox = no.prox;
                if (!gravar_no(anterior_idx, anterior_no, mensagem_erro)) return false;
            }

            // Devolve o no para a pilha de espacos livres.
            if (!liberar_no(atual, mensagem_erro)) return false;
            if (cabecalho_.chaves_ativas == 0) {
                mensagem_erro = "Contagem de chaves ativas inconsistente.";
                return false;
            }
            cabecalho_.chaves_ativas--;
            return gravar_cabecalho_tabela(mensagem_erro);
        }

        anterior_idx = atual;
        anterior_no = no;
        atual = no.prox;
    }

    // Chave nao existe.
    return true;
}

bool MotorArmazenamento::verificar_integridade(std::string& mensagem_erro) {
    if (!garantir_saudavel(mensagem_erro)) return false;

    if (!gravar_cabecalho_tabela(mensagem_erro)) return false;
    arq_tab_hash_.flush();
    arq_nos_.flush();
    arq_valores_.flush();
    if (!arq_tab_hash_ || !arq_nos_ || !arq_valores_) {
        mensagem_erro = "Erro ao sincronizar arquivos antes do VERIFY.";
        return false;
    }

    // 1. Revalida cabecalhos e tamanhos fisicos dos tres arquivos.
    CabecalhoTabelaHash cab{};
    if (!ler_e_validar_cabecalho_tabela(cab, mensagem_erro) ||
        !validar_cabecalho_nos(mensagem_erro) ||
        !validar_cabecalho_valores(mensagem_erro)) {
        return false;
    }

    uint64_t tam_tab = 0, tam_nos = 0, tam_val = 0;
    if (!obter_tamanho_arquivo(arq_tab_hash_, tam_tab) ||
        !obter_tamanho_arquivo(arq_nos_, tam_nos) ||
        !obter_tamanho_arquivo(arq_valores_, tam_val)) {
        mensagem_erro = "Falha ao consultar tamanhos dos arquivos durante VERIFY.";
        return false;
    }

    if (tam_tab != TAM_CABECALHO_TABELA + static_cast<uint64_t>(cab.num_compartimentos) * 8u ||
        tam_nos != TAM_CABECALHO_NOS + cab.total_nos * TAM_NO_BINARIO ||
        tam_val < TAM_CABECALHO_VALORES) {
        mensagem_erro = "Tamanho fisico inconsistente em um dos arquivos persistentes.";
        return false;
    }

    std::vector<bool> visitados(static_cast<std::size_t>(cab.total_nos), false);

    // 2. Percorre todos os compartimentos da tabela hash.
    uint64_t ativos_contados = 0;
    std::unordered_set<uint64_t> chaves_do_compartimento;

    for (uint32_t c = 0; c < cab.num_compartimentos; ++c) {
        int64_t atual = PONTEIRO_NULO;
        if (!ler_ponteiro_compartimento(c, atual, mensagem_erro)) return false;

        chaves_do_compartimento.clear();
        while (atual != PONTEIRO_NULO) {
            if (atual < 0 || static_cast<uint64_t>(atual) >= cab.total_nos) {
                mensagem_erro = "Ponteiro fora dos limites no compartimento " + std::to_string(c) + ".";
                return false;
            }
            if (visitados[static_cast<std::size_t>(atual)]) {
                mensagem_erro = "Ciclo ou no compartilhado detectado em nos.dat.";
                return false;
            }
            visitados[static_cast<std::size_t>(atual)] = true;

            NoLista no{};
            if (!ler_no(atual, no, mensagem_erro)) return false;
            if (no.estado != EstadoNo::OCUPADO) {
                mensagem_erro = "No LIBERADO encontrado em lista ativa.";
                return false;
            }
            if (calcular_compartimento(no.chave, cab.num_compartimentos) != c) {
                mensagem_erro = "Chave armazenada em compartimento incorreto.";
                return false;
            }
            if (!chaves_do_compartimento.insert(no.chave).second) {
                mensagem_erro = "Chave duplicada encontrada no mesmo compartimento.";
                return false;
            }
            if (!validar_valor_em_blocos(no.chave, no.deslocamento_valor, no.tamanho_valor,
                                         no.verificacao_valor, tam_val, mensagem_erro)) {
                return false;
            }

            ++ativos_contados;
            atual = no.prox;
        }
    }

    // 3. Percorre a lista de nos livres.
    uint64_t livres_contados = 0;
    int64_t livre = cab.cabeca_livres;
    while (livre != PONTEIRO_NULO) {
        if (livre < 0 || static_cast<uint64_t>(livre) >= cab.total_nos) {
            mensagem_erro = "Ponteiro fora dos limites na lista livre.";
            return false;
        }
        if (visitados[static_cast<std::size_t>(livre)]) {
            mensagem_erro = "Ciclo ou sobreposicao detectada na lista livre.";
            return false;
        }
        visitados[static_cast<std::size_t>(livre)] = true;

        NoLista no{};
        if (!ler_no(livre, no, mensagem_erro)) return false;
        if (no.estado != EstadoNo::LIBERADO) {
            mensagem_erro = "No OCUPADO encontrado na lista livre.";
            return false;
        }
        ++livres_contados;
        livre = no.prox;
    }

    // 4. Confere contagens totais (garante zero nos orfaos).
    if (ativos_contados != cab.chaves_ativas ||
        livres_contados != cab.total_livres ||
        ativos_contados + livres_contados != cab.total_nos) {
        mensagem_erro = "Divergencia nas contagens de nos ativos/livres.";
        return false;
    }

    return true;
}

}  // namespace armazenamento
