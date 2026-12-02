#ifndef JSON_LINHAS_HPP
#define JSON_LINHAS_HPP

#include <cstdint>
#include <string>

namespace armazenamento {

enum class TipoOperacao {
    DESCONHECIDA,
    PUT,
    GET,
    DELETE_OP,
    VERIFY
};

struct RequisicaoJson {
    bool possui_id = false;
    std::string id_bruto;
    TipoOperacao operacao = TipoOperacao::DESCONHECIDA;
    bool possui_chave = false;
    uint64_t chave = 0;
    bool possui_valor = false;
    std::string valor;
};

bool analisar_requisicao_json(const std::string& linha,
                              RequisicaoJson& saida,
                              std::string& mensagem_erro);

std::string formatar_resposta_ok(const std::string& id_bruto);
std::string formatar_resposta_ok_valor(const std::string& id_bruto, const std::string& valor);
std::string formatar_resposta_nao_encontrado(const std::string& id_bruto);
std::string formatar_resposta_erro(const std::string& id_bruto, const std::string& mensagem);

}  // namespace armazenamento

#endif  // JSON_LINHAS_HPP
