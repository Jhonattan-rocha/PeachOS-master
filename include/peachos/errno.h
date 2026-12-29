#ifndef PEACHOS_ABI_ERRNO_H
#define PEACHOS_ABI_ERRNO_H

/**
 * @file errno.h
 * @brief Códigos de erro do PeachOS (ABI compartilhada kernel ↔ userland).
 *
 * Convenção: funções do kernel e syscalls devolvem 0 (ou um valor útil
 * não negativo) em sucesso e o código NEGADO em erro, ex.: `return -ENOENT;`.
 * Os valores são fixos: programas já compilados dependem deles.
 */

#define EIO           1   /**< erro de entrada/saída (disco)                 */
#define EINVARG       2   /**< argumento inválido                            */
#define ENOMEM        3   /**< memória insuficiente                          */
#define EBADPATH      4   /**< caminho ou nome de arquivo inválido           */
#define EFSNOTUS      5   /**< o sistema de arquivos não é deste driver      */
#define ERDONLY       6   /**< somente leitura                               */
#define EUNIMP        7   /**< não implementado                              */
#define EISTKN        8   /**< recurso já em uso (ex.: slot de processo)     */
#define EINFORMAT     9   /**< formato de arquivo inválido (ex.: ELF)        */
#define ENODEV       10   /**< dispositivo inexistente                       */
#define ENOTDIR      11   /**< não é um diretório                            */
#define EEXIST       12   /**< já existe                                     */
#define EFATFULL     13   /**< sem clusters livres                           */
#define ENOSPC       14   /**< sem espaço (ex.: diretório raiz cheio)        */
#define ESEEK        15   /**< posição inválida                              */
#define ENOENT       16   /**< arquivo ou diretório não encontrado           */
#define EISDIR       17   /**< é um diretório                                */
#define ENOTEMPTY    18   /**< diretório não está vazio                      */
#define EBADF        19   /**< descritor de arquivo inválido                 */
#define EMFILE       20   /**< arquivos abertos demais                       */
#define ENAMETOOLONG 21   /**< nome ou caminho longo demais                  */
#define EFAULT       22   /**< ponteiro inválido vindo do usuário            */
#define ECHILD       23   /**< processo filho inexistente                    */
#define EBUSY        24   /**< recurso ocupado                               */
#define ESRCH        25   /**< processo não encontrado                       */
#define EPERM        26   /**< operação não permitida                        */
#define EXDEV        27   /**< operação entre discos diferentes              */

/* Rede (etapa 4b). Os nomes são os do Unix; os números, do PeachOS. */
#define ENOTSOCK        28   /**< o descritor não é um socket                 */
#define EAFNOSUPPORT    29   /**< família de endereços não suportada          */
#define EPROTONOSUPPORT 30   /**< tipo de socket ou protocolo não suportado   */
#define EADDRINUSE      31   /**< a porta já tem dono                         */
#define EADDRNOTAVAIL   32   /**< o endereço não é desta máquina              */
#define ENETUNREACH     33   /**< sem rota: rede não configurada              */
#define EAGAIN          34   /**< nada agora (sem dados, tempo esgotado ou
                                  fila cheia): tente de novo                  */
#define EDESTADDRREQ    35   /**< falta o endereço de destino                 */
#define EMSGSIZE        36   /**< mensagem grande demais para um datagrama    */
#define EACCES          37   /**< permissão negada (ex.: broadcast sem
                                  SO_BROADCAST)                               */
#define ENOPROTOOPT     38   /**< opção de socket desconhecida                */

#define PEACHOS_ERRNO_MAX 38

#endif
