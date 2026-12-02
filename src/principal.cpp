#include "json_linhas.hpp"
#include "motor_armazenamento.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

struct OpcoesLinhaComando {
    std::string diretorio_dados;
    std::string caminho_entrada;
    std::string caminho_saida;
    uint32_t num_compartimentos = armazenamento::NUM_COMPARTIMENTOS_PADRAO;
};

void imprimir_uso(const char* programa) {
    std::cerr << "Uso: " << programa
              << " --data-dir CAMINHO --input CAMINHO --output CAMINHO"
              << " [--compartimentos N]\n";
}

bool extrair_valor_flag(int argc,
                        char* argv[],
                        int& i,
                        const std::string& nome_flag,
                        std::string& destino) {
    const std::string arg = argv[i];
    if (arg == nome_flag) {
        if (i + 1 >= argc) {
            std::cerr << "Erro: opcao '" << nome_flag << "' exige um argumento.\n";
            return false;
        }
        destino = argv[++i];
        return true;
    }
    const std::string prefixo = nome_flag + "=";
    if (arg.rfind(prefixo, 0) == 0) {
        destino = arg.substr(prefixo.size());
        return true;
    }
    return false;
}

bool analisar_argumentos(int argc, char* argv[], OpcoesLinhaComando& opcoes) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        std::string valor_tmp;
        if (arg == "--help" || arg == "-h") {
            imprimir_uso(argv[0]);
            return false;
        }
        if (arg == "--data-dir" || arg.rfind("--data-dir=", 0) == 0) {
            if (!extrair_valor_flag(argc, argv, i, "--data-dir", opcoes.diretorio_dados)) {
                return false;
            }
        } else if (arg == "--input" || arg.rfind("--input=", 0) == 0) {
            if (!extrair_valor_flag(argc, argv, i, "--input", opcoes.caminho_entrada)) {
                return false;
            }
        } else if (arg == "--output" || arg.rfind("--output=", 0) == 0) {
            if (!extrair_valor_flag(argc, argv, i, "--output", opcoes.caminho_saida)) {
                return false;
            }
        } else if (arg == "--compartimentos" || arg.rfind("--compartimentos=", 0) == 0) {
            if (!extrair_valor_flag(argc, argv, i, "--compartimentos", valor_tmp)) {
                return false;
            }
            try {
                unsigned long n = std::stoul(valor_tmp);
                if (n == 0 || n > 10000000ul) {
                    std::cerr << "Erro: --compartimentos deve estar entre 1 e 10000000.\n";
                    return false;
                }
                opcoes.num_compartimentos = static_cast<uint32_t>(n);
            } catch (...) {
                std::cerr << "Erro: valor invalido para --compartimentos: '" << valor_tmp
                          << "'.\n";
                return false;
            }
        } else {
            std::cerr << "Erro: argumento desconhecido '" << arg << "'.\n";
            imprimir_uso(argv[0]);
            return false;
        }
    }

    if (opcoes.diretorio_dados.empty() || opcoes.caminho_entrada.empty() ||
        opcoes.caminho_saida.empty()) {
        std::cerr << "Erro: os parametros --data-dir, --input e --output sao obrigatorios.\n";
        imprimir_uso(argv[0]);
        return false;
    }
    return true;
}

bool linha_vazia(const std::string& linha) {
    return std::all_of(linha.begin(), linha.end(),
                       [](unsigned char c) { return std::isspace(c) != 0; });
}

}  // namespace

int main(int argc, char* argv[]) {
    OpcoesLinhaComando opcoes;
    if (!analisar_argumentos(argc, argv, opcoes)) {
        return 2;
    }

    std::ifstream arq_entrada(opcoes.caminho_entrada, std::ios::binary);
    if (!arq_entrada) {
        std::cerr << "Erro: nao foi possivel abrir o arquivo de entrada '"
                  << opcoes.caminho_entrada << "'.\n";
        return 1;
    }

    std::filesystem::path caminho_saida(opcoes.caminho_saida);
    if (caminho_saida.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(caminho_saida.parent_path(), ec);
        if (ec) {
            std::cerr << "Erro: nao foi possivel criar diretorio para o arquivo de saida '"
                      << opcoes.caminho_saida << "': " << ec.message() << "\n";
            return 1;
        }
    }

    std::ofstream arq_saida(opcoes.caminho_saida, std::ios::binary | std::ios::trunc);
    if (!arq_saida) {
        std::cerr << "Erro: nao foi possivel abrir o arquivo de saida '"
                  << opcoes.caminho_saida << "'.\n";
        return 1;
    }

    armazenamento::MotorArmazenamento motor;
    std::string erro;
    if (!motor.abrir(opcoes.diretorio_dados, erro, opcoes.num_compartimentos)) {
        std::cerr << "Erro ao abrir o motor de armazenamento: " << erro << "\n";
        return 1;
    }

    std::string linha;
    std::size_t numero_linha = 0;
    while (std::getline(arq_entrada, linha)) {
        ++numero_linha;
        if (!linha.empty() && linha.back() == '\r') {
            linha.pop_back();
        }
        if (linha_vazia(linha)) {
            continue;
        }

        armazenamento::RequisicaoJson req;
        std::string erro_parse;
        if (!armazenamento::analisar_requisicao_json(linha, req, erro_parse)) {
            arq_saida << armazenamento::formatar_resposta_erro(
                             req.possui_id ? req.id_bruto : "null",
                             "Linha " + std::to_string(numero_linha) + ": " + erro_parse)
                      << '\n';
            continue;
        }

        std::string erro_op;
        switch (req.operacao) {
            case armazenamento::TipoOperacao::PUT: {
                if (motor.inserir_ou_atualizar(req.chave, req.valor, erro_op)) {
                    arq_saida << armazenamento::formatar_resposta_ok(req.id_bruto) << '\n';
                } else {
                    arq_saida << armazenamento::formatar_resposta_erro(req.id_bruto, erro_op)
                              << '\n';
                }
                break;
            }
            case armazenamento::TipoOperacao::GET: {
                std::string valor_encontrado;
                auto res = motor.buscar(req.chave, valor_encontrado, erro_op);
                if (res == armazenamento::ResultadoBusca::ENCONTRADO) {
                    arq_saida << armazenamento::formatar_resposta_ok_valor(req.id_bruto,
                                                                           valor_encontrado)
                              << '\n';
                } else if (res == armazenamento::ResultadoBusca::NAO_ENCONTRADO) {
                    arq_saida << armazenamento::formatar_resposta_nao_encontrado(req.id_bruto)
                              << '\n';
                } else {
                    arq_saida << armazenamento::formatar_resposta_erro(req.id_bruto, erro_op)
                              << '\n';
                }
                break;
            }
            case armazenamento::TipoOperacao::DELETE_OP: {
                if (motor.remover(req.chave, erro_op)) {
                    arq_saida << armazenamento::formatar_resposta_ok(req.id_bruto) << '\n';
                } else {
                    arq_saida << armazenamento::formatar_resposta_erro(req.id_bruto, erro_op)
                              << '\n';
                }
                break;
            }
            case armazenamento::TipoOperacao::VERIFY: {
                if (motor.verificar_integridade(erro_op)) {
                    arq_saida << armazenamento::formatar_resposta_ok(req.id_bruto) << '\n';
                } else {
                    arq_saida << armazenamento::formatar_resposta_erro(req.id_bruto, erro_op)
                              << '\n';
                }
                break;
            }
            default: {
                arq_saida << armazenamento::formatar_resposta_erro(req.id_bruto,
                                                                   "Operacao nao suportada.")
                          << '\n';
                break;
            }
        }

        if (!arq_saida) {
            std::cerr << "Erro de escrita no arquivo de saida '" << opcoes.caminho_saida
                      << "'.\n";
            std::string erro_fechar;
            motor.fechar(erro_fechar);
            return 1;
        }
    }

    if (arq_entrada.bad()) {
        std::cerr << "Erro de leitura no arquivo de entrada '" << opcoes.caminho_entrada
                  << "'.\n";
        std::string erro_fechar;
        motor.fechar(erro_fechar);
        return 1;
    }

    arq_saida.flush();
    if (!arq_saida) {
        std::cerr << "Erro ao descarregar arquivo de saida '" << opcoes.caminho_saida << "'.\n";
        std::string erro_fechar;
        motor.fechar(erro_fechar);
        return 1;
    }

    std::string erro_fechar;
    if (!motor.fechar(erro_fechar)) {
        std::cerr << "Erro ao fechar o motor de armazenamento: " << erro_fechar << "\n";
        return 1;
    }

    return 0;
}
