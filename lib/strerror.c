#include "lib/strerror.h"
#include "peachos/errno.h"

static const char* const messages[PEACHOS_ERRNO_MAX + 1] = {
    [0]            = "sucesso",
    [EIO]          = "erro de entrada/saida",
    [EINVARG]      = "argumento invalido",
    [ENOMEM]       = "memoria insuficiente",
    [EBADPATH]     = "caminho ou nome invalido",
    [EFSNOTUS]     = "sistema de arquivos nao suportado",
    [ERDONLY]      = "somente leitura",
    [EUNIMP]       = "nao implementado",
    [EISTKN]       = "limite de processos atingido",
    [EINFORMAT]    = "formato de executavel invalido",
    [ENODEV]       = "dispositivo inexistente",
    [ENOTDIR]      = "nao e um diretorio",
    [EEXIST]       = "ja existe",
    [EFATFULL]     = "tabela FAT cheia",
    [ENOSPC]       = "sem espaco",
    [ESEEK]        = "posicao invalida",
    [ENOENT]       = "arquivo ou diretorio nao encontrado",
    [EISDIR]       = "e um diretorio",
    [ENOTEMPTY]    = "diretorio nao esta vazio",
    [EBADF]        = "descritor de arquivo invalido",
    [EMFILE]       = "arquivos abertos demais",
    [ENAMETOOLONG] = "nome longo demais",
    [EFAULT]       = "endereco invalido",
    [ECHILD]       = "processo filho inexistente",
    [EBUSY]        = "recurso ocupado",
    [ESRCH]        = "processo nao encontrado",
    [EPERM]        = "operacao nao permitida",
    [EXDEV]        = "origem e destino em discos diferentes",
    [ENOTSOCK]        = "nao e um socket",
    [EAFNOSUPPORT]    = "familia de enderecos nao suportada",
    [EPROTONOSUPPORT] = "protocolo nao suportado",
    [EADDRINUSE]      = "endereco em uso",
    [EADDRNOTAVAIL]   = "endereco indisponivel",
    [ENETUNREACH]     = "rede inacessivel",
    [EAGAIN]          = "recurso indisponivel no momento, tente de novo",
    [EDESTADDRREQ]    = "falta o endereco de destino",
    [EMSGSIZE]        = "mensagem longa demais",
    [EACCES]          = "permissao negada",
    [ENOPROTOOPT]     = "opcao nao suportada",
};

const char* peachos_strerror(int error)
{
    if (error < 0)
    {
        error = -error;
    }
    if (error > PEACHOS_ERRNO_MAX || !messages[error])
    {
        return "erro desconhecido";
    }
    return messages[error];
}
