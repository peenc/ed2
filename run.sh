#!/usr/bin/env bash
set -euo pipefail

DIR_RAIZ="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DIR_BUILD="${DIR_RAIZ}/build"

SISTEMA="$(uname -s 2>/dev/null || echo Linux)"
case "${SISTEMA}" in
    MINGW*|MSYS*|CYGWIN*)
        BINARIO="${DIR_BUILD}/motor_armazenamento.exe"
        ;;
    *)
        BINARIO="${DIR_BUILD}/motor_armazenamento"
        ;;
esac

FONTES=(
    "${DIR_RAIZ}/src/json_linhas.cpp"
    "${DIR_RAIZ}/src/motor_armazenamento.cpp"
    "${DIR_RAIZ}/src/principal.cpp"
)

CABECALHOS=(
    "${DIR_RAIZ}/src/json_linhas.hpp"
    "${DIR_RAIZ}/src/motor_armazenamento.hpp"
)

precisa_compilar() {
    if [[ ! -x "${BINARIO}" ]]; then
        return 0
    fi
    local arq
    for arq in "${FONTES[@]}" "${CABECALHOS[@]}"; do
        if [[ "${arq}" -nt "${BINARIO}" ]]; then
            return 0
        fi
    done
    return 1
}

if precisa_compilar; then
    mkdir -p "${DIR_BUILD}"
    if command -v g++ >/dev/null 2>&1; then
        COMPILADOR="g++"
    elif command -v clang++ >/dev/null 2>&1; then
        COMPILADOR="clang++"
    else
        echo "Erro: compilador C++17 (g++ ou clang++) nao encontrado no sistema." >&2
        exit 1
    fi

    "${COMPILADOR}" -std=c++17 -O2 -Wall -Wextra -Wpedantic \
        "${FONTES[@]}" -o "${BINARIO}"
fi

exec "${BINARIO}" "$@"
