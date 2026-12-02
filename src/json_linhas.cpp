#include "json_linhas.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <limits>

namespace armazenamento {
namespace {

std::string escapar_string_json(const std::string& texto) {
    std::string saida = "\"";
    for (unsigned char c : texto) {
        switch (c) {
            case '"':  saida += "\\\""; break;
            case '\\': saida += "\\\\"; break;
            case '\b': saida += "\\b";  break;
            case '\f': saida += "\\f";  break;
            case '\n': saida += "\\n";  break;
            case '\r': saida += "\\r";  break;
            case '\t': saida += "\\t";  break;
            default:
                if (c < 32) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    saida += buf;
                } else {
                    saida.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    saida.push_back('"');
    return saida;
}

bool ler_hex4(const std::string& s, std::size_t inicio, uint32_t& valor) {
    if (inicio + 4 > s.size()) return false;
    valor = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        char c = s[inicio + i];
        valor *= 16;
        if (c >= '0' && c <= '9') valor += static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') valor += static_cast<uint32_t>(10 + c - 'a');
        else if (c >= 'A' && c <= 'F') valor += static_cast<uint32_t>(10 + c - 'A');
        else return false;
    }
    return true;
}

void adicionar_utf8(std::string& destino, uint32_t codigo) {
    if (codigo <= 0x7Fu) {
        destino.push_back(static_cast<char>(codigo));
    } else if (codigo <= 0x7FFu) {
        destino.push_back(static_cast<char>(0xC0u | (codigo >> 6)));
        destino.push_back(static_cast<char>(0x80u | (codigo & 0x3Fu)));
    } else if (codigo <= 0xFFFFu) {
        destino.push_back(static_cast<char>(0xE0u | (codigo >> 12)));
        destino.push_back(static_cast<char>(0x80u | ((codigo >> 6) & 0x3Fu)));
        destino.push_back(static_cast<char>(0x80u | (codigo & 0x3Fu)));
    } else {
        destino.push_back(static_cast<char>(0xF0u | (codigo >> 18)));
        destino.push_back(static_cast<char>(0x80u | ((codigo >> 12) & 0x3Fu)));
        destino.push_back(static_cast<char>(0x80u | ((codigo >> 6) & 0x3Fu)));
        destino.push_back(static_cast<char>(0x80u | (codigo & 0x3Fu)));
    }
}

class LeitorJson {
public:
    explicit LeitorJson(const std::string& linha) : s_(linha), pos_(0) {}

    bool ler_requisicao(RequisicaoJson& req, std::string& erro) {
        pular_espacos();
        if (!consumir('{')) {
            erro = "Cada linha deve ser um objeto JSON iniciado por '{'.";
            return false;
        }

        std::string nome_op;
        bool possui_op = false;

        pular_espacos();
        if (consumir('}')) {
            erro = "Objeto JSON vazio.";
            return false;
        }

        while (true) {
            pular_espacos();
            std::string campo;
            if (!ler_string(campo, erro)) return false;

            pular_espacos();
            if (!consumir(':')) {
                erro = "Esperado ':' apos nome do campo.";
                return false;
            }

            pular_espacos();
            if (campo == "id") {
                if (!ler_id(req.id_bruto, erro)) return false;
                req.possui_id = true;
            } else if (campo == "op") {
                if (!ler_string(nome_op, erro)) {
                    erro = "Campo 'op' deve ser string.";
                    return false;
                }
                possui_op = true;
            } else if (campo == "key") {
                if (!ler_uint64(req.chave, erro)) return false;
                req.possui_chave = true;
            } else if (campo == "value") {
                if (!ler_string(req.valor, erro)) {
                    erro = "Campo 'value' deve ser string UTF-8.";
                    return false;
                }
                req.possui_valor = true;
            } else {
                if (!pular_valor(erro)) return false;
            }

            pular_espacos();
            if (consumir(',')) continue;
            if (consumir('}')) break;
            erro = "Esperado ',' ou '}' no objeto JSON.";
            return false;
        }

        pular_espacos();
        if (pos_ != s_.size()) {
            erro = "Caracteres extras apos o objeto JSON.";
            return false;
        }

        if (!req.possui_id) {
            erro = "Campo obrigatorio 'id' ausente.";
            return false;
        }
        if (!possui_op) {
            erro = "Campo obrigatorio 'op' ausente.";
            return false;
        }

        std::transform(nome_op.begin(), nome_op.end(), nome_op.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (nome_op == "put") {
            req.operacao = TipoOperacao::PUT;
            if (!req.possui_chave || !req.possui_valor) {
                erro = "Operacao 'put' exige os campos 'key' e 'value'.";
                return false;
            }
        } else if (nome_op == "get") {
            req.operacao = TipoOperacao::GET;
            if (!req.possui_chave) {
                erro = "Operacao 'get' exige o campo 'key'.";
                return false;
            }
        } else if (nome_op == "delete") {
            req.operacao = TipoOperacao::DELETE_OP;
            if (!req.possui_chave) {
                erro = "Operacao 'delete' exige o campo 'key'.";
                return false;
            }
        } else if (nome_op == "verify") {
            req.operacao = TipoOperacao::VERIFY;
        } else {
            erro = "Operacao desconhecida: '" + nome_op + "'.";
            return false;
        }
        return true;
    }

private:
    const std::string& s_;
    std::size_t pos_;

    void pular_espacos() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
        }
    }

    bool consumir(char c) {
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ler_string(std::string& saida, std::string& erro) {
        if (!consumir('"')) {
            erro = "Esperada string iniciada por aspas.";
            return false;
        }
        saida.clear();
        while (pos_ < s_.size()) {
            unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '"') return true;
            if (c < 32) {
                erro = "Caractere de controle invalido dentro de string JSON.";
                return false;
            }
            if (c != '\\') {
                saida.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= s_.size()) {
                erro = "Escape incompleto em string JSON.";
                return false;
            }
            char esc = s_[pos_++];
            switch (esc) {
                case '"':  saida.push_back('"');  break;
                case '\\': saida.push_back('\\'); break;
                case '/':  saida.push_back('/');  break;
                case 'b':  saida.push_back('\b'); break;
                case 'f':  saida.push_back('\f'); break;
                case 'n':  saida.push_back('\n'); break;
                case 'r':  saida.push_back('\r'); break;
                case 't':  saida.push_back('\t'); break;
                case 'u': {
                    uint32_t codigo = 0;
                    if (!ler_hex4(s_, pos_, codigo)) {
                        erro = "Escape \\uXXXX invalido.";
                        return false;
                    }
                    pos_ += 4;
                    // Trata par substituto UTF-16 (ex.: emojis).
                    if (codigo >= 0xD800u && codigo <= 0xDBFFu) {
                        uint32_t baixo = 0;
                        if (pos_ + 6 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u' ||
                            !ler_hex4(s_, pos_ + 2, baixo) || baixo < 0xDC00u || baixo > 0xDFFFu) {
                            erro = "Par substituto UTF-16 invalido.";
                            return false;
                        }
                        pos_ += 6;
                        codigo = 0x10000u + (((codigo - 0xD800u) << 10) | (baixo - 0xDC00u));
                    }
                    adicionar_utf8(saida, codigo);
                    break;
                }
                default:
                    erro = "Sequencia de escape invalida em string JSON.";
                    return false;
            }
        }
        erro = "String JSON nao fechada.";
        return false;
    }

    bool ler_uint64(uint64_t& saida, std::string& erro) {
        if (pos_ >= s_.size() || s_[pos_] == '-' ||
            !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            erro = "Campo 'key' deve ser um inteiro sem sinal de 64 bits (uint64 >= 0).";
            return false;
        }
        if (s_[pos_] == '0' && pos_ + 1 < s_.size() &&
            std::isdigit(static_cast<unsigned char>(s_[pos_ + 1]))) {
            erro = "Numero JSON com zero a esquerda invalido.";
            return false;
        }
        uint64_t valor = 0;
        constexpr uint64_t maximo = std::numeric_limits<uint64_t>::max();
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            uint64_t digito = static_cast<uint64_t>(s_[pos_] - '0');
            if (valor > (maximo - digito) / 10) {
                erro = "Campo 'key' excede o limite de uint64.";
                return false;
            }
            valor = valor * 10 + digito;
            ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E')) {
            erro = "Campo 'key' deve ser inteiro exato.";
            return false;
        }
        saida = valor;
        return true;
    }

    bool ler_id(std::string& id_bruto, std::string& erro) {
        if (pos_ >= s_.size()) {
            erro = "Valor ausente para o campo 'id'.";
            return false;
        }
        if (s_[pos_] == '"') {
            std::string texto;
            if (!ler_string(texto, erro)) return false;
            id_bruto = escapar_string_json(texto);
            return true;
        }
        std::size_t inicio = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            erro = "Campo 'id' deve ser inteiro ou string.";
            return false;
        }
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E')) {
            erro = "Campo 'id' numerico deve ser inteiro.";
            return false;
        }
        id_bruto = s_.substr(inicio, pos_ - inicio);
        return true;
    }

    bool pular_valor(std::string& erro) {
        pular_espacos();
        if (pos_ >= s_.size()) {
            erro = "Valor JSON inesperado.";
            return false;
        }
        char c = s_[pos_];
        if (c == '"') {
            std::string tmp;
            return ler_string(tmp, erro);
        }
        if (c == '{' || c == '[') {
            char abre = c;
            char fecha = (c == '{') ? '}' : ']';
            int nivel = 0;
            while (pos_ < s_.size()) {
                if (s_[pos_] == '"') {
                    std::string tmp;
                    if (!ler_string(tmp, erro)) return false;
                    continue;
                }
                if (s_[pos_] == abre) ++nivel;
                else if (s_[pos_] == fecha && --nivel == 0) {
                    ++pos_;
                    return true;
                }
                ++pos_;
            }
            erro = "Estrutura JSON nao fechada.";
            return false;
        }
        while (pos_ < s_.size() && s_[pos_] != ',' && s_[pos_] != '}' &&
               !std::isspace(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
        }
        return true;
    }
};

}  // namespace

bool analisar_requisicao_json(const std::string& linha,
                              RequisicaoJson& saida,
                              std::string& mensagem_erro) {
    saida = RequisicaoJson{};
    LeitorJson leitor(linha);
    return leitor.ler_requisicao(saida, mensagem_erro);
}

std::string formatar_resposta_ok(const std::string& id_bruto) {
    return "{\"id\":" + id_bruto + ",\"status\":\"ok\"}";
}

std::string formatar_resposta_ok_valor(const std::string& id_bruto, const std::string& valor) {
    return "{\"id\":" + id_bruto + ",\"status\":\"ok\",\"value\":" +
           escapar_string_json(valor) + "}";
}

std::string formatar_resposta_nao_encontrado(const std::string& id_bruto) {
    return "{\"id\":" + id_bruto + ",\"status\":\"not_found\"}";
}

std::string formatar_resposta_erro(const std::string& id_bruto, const std::string& mensagem) {
    std::string id_seguro = id_bruto.empty() ? "null" : id_bruto;
    return "{\"id\":" + id_seguro + ",\"status\":\"error\",\"message\":" +
           escapar_string_json(mensagem) + "}";
}

}  // namespace armazenamento
