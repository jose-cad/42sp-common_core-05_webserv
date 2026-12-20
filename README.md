*Este projeto foi criado como parte do currículo da 42 por jose-cad.*

---
# Webserv - Servidor HTTP em C++98

## Descrição

**Webserv** é um servidor HTTP/1.1 leve e não-bloqueante, implementado do zero em C++98. Este projeto demonstra conceitos centrais de programação de sistemas, incluindo programação de sockets, operações de I/O multiplexado, parsing de configuração e execução de scripts CGI.

O servidor é capaz de:
- Servir conteúdo estático e dinâmico
- Lidar com múltiplas conexões de clientes simultâneas sem threads
- Executar scripts CGI (Python, shell, etc.)
- Gerenciar uploads HTTP e operações de arquivo
- Processar métodos HTTP padrão: GET, POST, DELETE
- Redirecionar requisições conforme configurado
- Gerenciar cookies e sessões
- Suportar múltiplas configurações de servidor em portas diferentes

Construído inteiramente do zero, o Webserv ajuda a responder a pergunta fundamental: **"Por que toda URL começa com HTTP?"**

---

## Funcionalidades Principais

✅ **I/O Não-Bloqueante** - Uma única chamada `poll()` gerencia todos os descritores (sockets, pipes do CGI e arquivos)  
✅ **Suporte Multi-Servidor** - Vários `listen` (porta ou `interface:porta`) e virtual hosts por `server_name`  
✅ **Configuração Flexível** - Formato de arquivo `.conf` similar ao NGINX  
✅ **Métodos HTTP** - GET, POST, DELETE com restrições por localização  
✅ **Execução CGI** - Executa scripts com variáveis de ambiente corretas  
✅ **Tratamento de Erros** - Páginas de erro personalizáveis e códigos de status  
✅ **Upload de Arquivos** - Envio de arquivos de cliente com armazenamento configurável  
✅ **Cookies & Sessões** - Bônus: Suporte a gerenciamento de sessão e cookies  
✅ **Listagem de Diretório** - Autoindex de diretório configurável  
✅ **Redirecionamento de Requisição** - Redirecionamentos HTTP 301/302/303/307/308  
✅ **Vários tipos de CGI** - Python (`.py`) e shell (`.sh`) na mesma rota  
✅ **Timeouts** - Conexão ociosa (`client_timeout`, 408 para requisição incompleta) e CGI travado (30 s sem produzir saída → 504)  

---

## Requisitos

- **Compilador C++**: g++ ou clang++ com suporte C++98
- **SO**: Linux (usa `SOCK_CLOEXEC` e `O_CLOEXEC`)
- **Ferramenta de Build**: GNU Make
- **Bibliotecas**: Apenas bibliotecas padrão C/C++ (sem dependências externas)

### Flags de Compilação

```bash
-Wall -Wextra -Werror -std=c++98
```

---

## Instruções

### Compilando o Servidor

```bash
make        # compila
make re     # recompila do zero
```

Isso gera o executável `webserv`.

### Estrutura do Projeto

```
.
├── Makefile                 # Configuração de build
├── webserv.conf             # Configuração principal (demonstração + tester da 42)
├── conf/                    # Configs pequenos, um por item da avaliação
├── tests/                   # Testes de integração (run_tests.py)
├── README.md                # Este arquivo
│
├── includes/                # Arquivos de cabeçalho
│   ├── WebServ.hpp         # Classe principal do servidor (event loop baseado em poll)
│   ├── Client.hpp          # Handler de conexão de cliente
│   ├── HttpRequest.hpp     # Parser de requisição HTTP
│   ├── HttpResponse.hpp    # Gerador de resposta HTTP
│   ├── CgiHandler.hpp      # Execução de script CGI
│   ├── Multipart.hpp       # Parser incremental de multipart/form-data
│   ├── FileQueue.hpp       # Escritas em arquivo feitas via poll()
│   ├── Config.hpp          # Parser de arquivo de configuração
│   ├── ServerConfig.hpp    # Configurações por servidor
│   ├── LocationConfig.hpp  # Configurações por rota
│   └── SocketUtils.hpp     # Utilitários de socket
│
├── srcs/                    # Arquivos fonte
│   ├── main.cpp            # Ponto de entrada
│   ├── server/
│   │   ├── WebServ.cpp     # Event loop & multiplexer
│   │   ├── Client.cpp      # Gerenciamento de cliente
│   │   ├── FileQueue.cpp   # Fila de escrita em arquivos
│   │   └── SocketUtils.cpp # Operações de socket
│   ├── http/
│   │   ├── HttpRequest.cpp  # Parsing de requisição
│   │   ├── HttpResponse.cpp # Geração de resposta
│   │   ├── CgiHandler.cpp   # Fork & execução CGI
│   │   └── Multipart.cpp    # Upload multipart em fluxo
│   └── config/
│       ├── Config.cpp       # Parser de configuração principal
│       ├── ServerConfig.cpp # Parsing de bloco server
│       └── LocationConfig.cpp # Parsing de bloco location
│
├── www/                     # Diretório raiz web
│   ├── index.html          # Página de índice padrão
│   ├── 404.html            # Página de erro não encontrado
│   ├── errors/             # Páginas de erro usadas por conf/limits.conf
│   ├── cgi-bin/            # Scripts CGI
│   │   ├── hello.py        # Script Python de demonstração
│   │   ├── hello.sh        # Script shell de demonstração
│   │   ├── session.py      # Demonstração de cookie via CGI (contador no próprio cookie)
│   │   └── error_script.py # Teste de tratamento de erro
│   └── uploads/            # Diretório de upload de arquivo
│
└── YoupiBanane/             # Estrutura de diretório de teste
    ├── youpi.bla           # Arquivos de teste
    ├── youpi.bad_extension
    ├── nop/
    └── Yeah/
```

---

## Uso

### Executando o Servidor

```bash
./webserv webserv.conf   # ou só ./webserv, que carrega webserv.conf
```

O servidor iniciará e exibirá:
```
Server listening on 0.0.0.0:8080
Server listening on 0.0.0.0:8081
WebServ is running...
```

Sem argumento, o programa carrega `webserv.conf` do diretório atual. Com mais de um argumento, mostra o uso e sai com código 1. Se o config for inválido ou alguma porta não puder ser aberta, o servidor não sobe (mensagem `Fatal Error: ...` e código 1).

Pressione `Ctrl+C` para encerrar graciosamente.

### Arquivo de Configuração (webserv.conf)

O arquivo de configuração define o comportamento do servidor usando sintaxe similar a NGINX:

```nginx
server {
    listen 8080;                      # ou 127.0.0.1:8080; pode repetir
    server_name localhost;
    root www;
    index index.html;
    error_page 404 /404.html;
    client_max_body_size 1M;
    client_timeout 60;

    location / {
        allow_methods GET;
        autoindex on;
    }

    location /cgi-bin/ {
        allow_methods GET POST;
        root www/cgi-bin;
        cgi_ext .py;
        cgi_path /usr/bin/python3;
        cgi .sh /bin/sh;
    }

    location /google {
        return 302 https://www.google.com;
    }

    location /uploads/ {
        allow_methods GET POST DELETE;
        root www/uploads;
        upload_store www/uploads;
    }
}
```

**Formato:** toda diretiva termina com `;`. As linhas `server {`, `location <caminho> {` e `}` não levam `;`, e a `{` fica na mesma linha. `#` começa um comentário. Diretiva desconhecida, argumento inválido ou diretiva repetida são erro de config, com o número da linha. Caminhos relativos (`root`, `upload_store`, interpretadores do CGI) são relativos ao diretório de onde o servidor foi iniciado.

### Diretivas de Configuração

**Bloco `server`**

| Diretiva | Descrição | Exemplo |
|-----------|-----------|---------|
| `listen` | Porta ou `interface:porta`; pode repetir | `listen 127.0.0.1:8080;` |
| `server_name` | Nome usado para escolher o servidor pelo header `Host` | `server_name localhost;` |
| `root` | Diretório raiz de documentos | `root www;` |
| `index` | Arquivo padrão para diretórios (herdado pelas locations) | `index index.html;` |
| `error_page` | Página de erro personalizada (caminho relativo ao `root`) | `error_page 404 /404.html;` |
| `client_max_body_size` | Tamanho máximo do corpo (sufixos K, M, G) | `client_max_body_size 10M;` |
| `client_timeout` | Segundos sem atividade até fechar a conexão (padrão 60) | `client_timeout 30;` |

**Bloco `location`**

| Diretiva | Descrição | Exemplo |
|-----------|-----------|---------|
| `root` | Diretório raiz da rota | `root www/cgi-bin;` |
| `index` | Arquivo padrão para diretórios | `index index.html;` |
| `autoindex` | Listagem de diretório (`on`/`off`) | `autoindex on;` |
| `allow_methods` | Métodos aceitos (`GET`, `POST`, `DELETE`) | `allow_methods GET POST;` |
| `cgi_ext` + `cgi_path` | Um par extensão → interpretador | `cgi_ext .py;` `cgi_path /usr/bin/python3;` |
| `cgi` | Extensão → interpretador; pode repetir | `cgi .sh /bin/sh;` |
| `cgi_methods` | Métodos que executam o CGI (os outros servem o arquivo) | `cgi_methods POST;` |
| `client_max_body_size` | Limite de corpo da rota | `client_max_body_size 100;` |
| `upload_store` | Diretório de upload (precisa existir) | `upload_store www/uploads;` |
| `return` | Redirecionamento (301, 302, 303, 307, 308) | `return 302 https://example.com;` |

Regras de cada servidor:
- Mesmo `interface:porta` com `server_name` diferentes = virtual hosts. Mesmo `interface:porta` com o mesmo `server_name` é recusado (`conf/duplicate.conf`).
- Upload: formulário `multipart/form-data` (um ou vários arquivos) ou corpo cru, salvo com o último componente da URL. Um arquivo existente nunca é sobrescrito (`nome_1.ext`, `nome_2.ext`...). Resposta `201 Created` com `Location`.
- CGI: roda no diretório do script, com `SCRIPT_NAME`, `SCRIPT_FILENAME`, `PATH_INFO`, `QUERY_STRING`, `REQUEST_URI`, `SERVER_NAME`, `SERVER_PORT`, `REMOTE_ADDR`, `CONTENT_LENGTH`, `CONTENT_TYPE` e um `HTTP_*` por header. Os headers devolvidos pelo script (ex.: `Set-Cookie`) chegam ao cliente. Script inexistente: o interpretador decide (o tester da 42 exige isso para `.bla`).

### Configs de Demonstração (`conf/`)

| Arquivo | Demonstra |
|---|---|
| `conf/multi_port.conf` | 2 portas com sites diferentes (8082 e 8083) |
| `conf/vhosts.conf` | mesma porta com `server_name` diferentes (`curl --resolve`) |
| `conf/duplicate.conf` | mesma `interface:porta` + `server_name` repetidos: **não sobe** |
| `conf/interface.conf` | `listen 127.0.0.1:8086` |
| `conf/limits.conf` | `client_max_body_size` pequeno + páginas de erro 404, 405 e 413 |

---

## Testes

### Testes Rápidos

```bash
# Testar requisição GET básica
curl http://localhost:8080/

# Testar redirecionamento
curl -L http://localhost:8080/google

# Testar POST (upload de arquivo)
curl -X POST -F "file=@myfile.txt" http://localhost:8080/uploads/

# Testar DELETE
curl -X DELETE http://localhost:8080/testfile.txt

# Testar script CGI
curl http://localhost:8080/cgi-bin/hello.py

# Testar sessão/cookies
curl -i http://localhost:8080/cgi-bin/session.py

# Testar o CGI em shell
curl "http://localhost:8080/cgi-bin/hello.sh?nome=42SP"
```

### Testes Automatizados

```bash
make && python3 tests/run_tests.py            # todos os casos (T01–T61)
python3 tests/run_tests.py --skip-slow        # sem os casos de mais de 10 s
```

Detalhes em `tests/README.md`. Os testes sobem `./webserv tests/test.conf` nas portas 8180/8181.

### Tester da 42

O `webserv.conf` é compatível com o tester oficial. O `tester` e o `cgi_tester` **não** são versionados: copie-os para a raiz do repositório (o config usa `./cgi_tester`), rode e apague depois:

```bash
./webserv webserv.conf &
./tester http://localhost:8080
```

### Testes Avançados

**Usando telnet para HTTP bruto:**
```bash
telnet localhost 8080
GET / HTTP/1.1
Host: localhost
```

**Usando o navegador:**
- Navegue até `http://localhost:8080`
- Clique nos links de recursos de teste para validar recursos
- Faça upload de arquivos via formulário POST

---

## Conformidade com Especificação HTTP

O servidor implementa HTTP/1.1 conforme especificado em:
- **RFC 7230**: HTTP/1.1 Message Syntax and Routing (incluindo `Transfer-Encoding: chunked`)
- **RFC 7231**: HTTP/1.1 Semantics and Content
- **RFC 3875**: Common Gateway Interface (CGI/1.1)

### Códigos de Status Suportados

| Código | Significado |
|--------|------------|
| 200 | OK |
| 100 | Continue (resposta a `Expect: 100-continue`) |
| 201 | Created (upload salvo; header `Location`) |
| 301, 302, 303, 307, 308 | Redirecionamentos configurados com `return` |
| 400 | Bad Request (requisição malformada, sem `Host` em HTTP/1.1, multipart inválido) |
| 403 | Forbidden (sem permissão de leitura; DELETE sem permissão ou em diretório) |
| 404 | Not Found |
| 405 | Method Not Allowed (com header `Allow`) |
| 408 | Request Timeout (requisição incompleta após `client_timeout`) |
| 413 | Payload Too Large (verificado assim que os headers chegam) |
| 414 | URI Too Long (alvo com mais de 8 KB) |
| 431 | Request Header Fields Too Large (headers com mais de 16 KB) |
| 500 | Internal Server Error (CGI terminou com erro) |
| 501 | Not Implemented (`Transfer-Encoding` diferente de `chunked`) |
| 502 | Bad Gateway (CGI sem bloco de headers) |
| 504 | Gateway Timeout (CGI 30 s sem produzir saída) |
| 505 | HTTP Version Not Supported |

### Métodos Suportados

- `GET` - Recuperar recursos
- `POST` - Enviar dados / fazer upload de arquivos
- `DELETE` - Remover recursos

---

## Arquitetura & Design

### Modelo Event-Driven Não-Bloqueante

Webserv usa uma única chamada `poll()` para multiplexar todo o I/O. O conjunto de descritores é remontado a cada volta do loop a partir do estado de cada conexão, e cada descritor recebe no máximo uma leitura ou escrita por volta:

```
┌─────────────────────────────────┐
│      poll() Event Loop          │
├─────────────────────────────────┤
│                                 │
│  Server Sockets (Accept)        │
│  Client Sockets (Read/Write)    │
│  CGI Pipes (Output)             │
│  Arquivos (corpo, upload,       │
│  saída do CGI, resposta)        │
│                                 │
└─────────────────────────────────┘
     ↓                ↓              ↓
┌─────────┐  ┌──────────────┐  ┌────────┐
│ Accept  │  │ Read/Process │  │ CGI    │
│ Client  │  │ HTTP Request │  │ Output │
└─────────┘  └──────────────┘  └────────┘
```

**Por que poll()?** Ele monitora todos os descritores de arquivo em uma única chamada de sistema, eliminando a sobrecarga de verificações por descritor e habilitando verdadeira operação não-bloqueante.

**Arquivos também passam pelo `poll()`.** O corpo da requisição, os uploads e a saída do CGI são acumulados em memória (no máximo 1 MB por conexão; acima disso o servidor para de ler o socket ou o pipe) e gravados quando o `poll()` indica o arquivo pronto. A resposta a partir de arquivo é lida do mesmo jeito. As páginas de erro são carregadas na inicialização, junto com o config. Fora do loop só há leitura do config e o processo filho do CGI. O `errno` nunca é consultado: o retorno de cada chamada decide o que fazer.

### Divisão de Módulos

**Módulo Config** (`Config`, `ServerConfig`, `LocationConfig`)
- Parser estrito: diretiva desconhecida, argumento inválido, `;` faltando ou diretiva repetida param o servidor com `Config error at line N: ...`
- Resolve `listen interface:porta` com `getaddrinfo` e recusa servidores duplicados e endereços conflitantes
- Converte caminhos relativos em absolutos (a partir do `PWD`, validado com `stat`) e carrega as páginas de erro na memória

**Módulo HTTP** (`HttpRequest`, `HttpResponse`, `CgiHandler`, `Multipart`)
- `HttpRequest`: linha de requisição, headers (nomes sem diferenciar maiúsculas), decodificação de `%XX` e normalização de `.`/`..`
- `HttpResponse` decide a resposta em duas fases: assim que os headers chegam (erros, redirect, GET, DELETE, limite de corpo) e depois do corpo (upload, login de sessão)
- `CgiHandler`: ambiente do CGI, `fork`/`execve` no diretório do script e leitura dos headers devolvidos pelo script
- `Multipart`: parser incremental de `multipart/form-data`, alimentado à medida que o corpo chega

**Módulo Server** (`WebServ`, `Client`, `FileQueue`, `SocketUtils`)
- `WebServ`: o loop do `poll()`; cada `Client` passa por `READING_HEADERS` → `READING_BODY` → `FLUSHING_BODY` → `CGI_RUNNING` → `SENDING`
- `Client`: estado da conexão, decodificação do corpo (Content-Length ou chunked) e buffers de envio
- `FileQueue`: escritas em arquivo (corpo, uploads, saída do CGI) feitas só quando o `poll()` libera
- Timeouts de cliente (408) e de CGI (504), exceções isoladas por conexão (500) e encerramento limpo com SIGINT/SIGTERM

---

## Decisões Técnicas

### 1. poll() Sobre select()

**Escolha:** `poll()` para multiplexing  
**Justificativa:** 
- Sem limite de descritor de arquivo (FD_SETSIZE)
- Interface mais limpa para gerenciar muitos sockets
- Melhor performance com conjuntos de descritores de arquivo esparsos

### 2. Estado do CGI dentro do Cliente

**Escolha:** cada `Client` guarda o pid, o pipe e a saída do seu CGI  
**Justificativa:**
- O fim do CGI é detectado com `waitpid(..., WNOHANG)`, sem travar o loop
- CGI travado: `SIGKILL` após 30 s sem produzir saída e resposta 504 (como o `fastcgi_read_timeout` do NGINX: um CGI lento que continua respondendo não é cortado)
- Ao encerrar (Ctrl+C ou `kill`), os CGIs vivos são mortos e os temporários apagados

### 3. Matching de Caminho Mais Longo para Locations

**Escolha:** Iterar todas as locations, fazer match do caminho mais longo  
**Justificativa:**
- Corresponde ao comportamento do NGINX
- Simples de entender e debugar
- Performance suficiente para configurações típicas

### 4. Fork/Exec para CGI (Sem Thread Pool)

**Escolha:** Fork processo por requisição CGI  
**Justificativa:**
- Segue a filosofia Unix (um processo por tarefa)
- Gerenciamento simples do ciclo de vida do processo
- Evita complexidade de threading
- Separação limpa entre parent/child

### 5. Mapa de Sessões no Servidor

**Escolha:** `std::map` membro de `WebServ`  
**Justificativa:**
- Dados de sessão sobrevivem através de requisições HTTP
- Acesso simples sem chains de ponteiros complexas
- Aceitável para servidor single-threaded

---

## Recursos Bônus

Além da especificação necessária, esta implementação inclui:

✨ **Suporte a Cookies**
- Parsing automático de cookies do header `Cookie:`
- Geração de header `Set-Cookie:`
- Persistência de dados de sessão

✨ **Gerenciamento de Sessão**
- ID de sessão imprevisível (tempo + contador + `rand`, em hexadecimal)
- Armazenamento de sessão no servidor; sessões com mais de 1 h são descartadas
- Nome do usuário escapado no HTML (sem XSS)
- Rotas `/session_login` → `/session_profile`; `www/cgi-bin/session.py` mostra um cookie definido pelo CGI (`cgi_visits`, com nome próprio para não sobrescrever o `session_id`)

✨ **Testes de Tratamento de Erro**
- Scripts de demonstração para timeout (infinite_loop.py, 504 após 30 s)
- Recuperação de erro (error_script.py)
- Automação de teste abrangente

---

## Solução de Problemas

### Porta Já em Uso
```bash
# Matar qualquer processo usando a porta 8080
lsof -i :8080 | grep -v PID | awk '{print $2}' | xargs kill -9

# Ou usar fuser
fuser -k 8080/tcp
```

### Script CGI Não Executando
- Verifique se `cgi_path` aponta para um interpretador válido
- O script não precisa de `chmod +x`: o interpretador o recebe como argumento
- Verifique se `cgi_ext` corresponde à extensão do script
- Verifique saída CGI: `curl http://localhost:8080/cgi-bin/hello.py`

### Erros de Parsing de Configuração
- A mensagem `Config error at line N: ...` aponta a linha e o motivo
- `upload_store` precisa existir e ser diretório; o arquivo de cada `error_page` precisa existir
- Todo `server` precisa de pelo menos um `listen`; o mesmo `interface:porta` com o mesmo `server_name` é recusado, assim como `0.0.0.0:porta` junto com um endereço específico na mesma porta

---

## Recursos

### Documentação e Referências Clássicas

**Especificações HTTP**
- [RFC 7230 - HTTP/1.1 Message Syntax](https://tools.ietf.org/html/rfc7230)
- [RFC 7231 - HTTP/1.1 Semantics](https://tools.ietf.org/html/rfc7231)
- [RFC 3875 - CGI/1.1](https://tools.ietf.org/html/rfc3875)

**Programação de Sistemas**
- [poll() man page](https://man7.org/linux/man-pages/man2/poll.2.html)
- [socket() man page](https://man7.org/linux/man-pages/man2/socket.2.html)
- [fork() & execve() guide](https://man7.org/linux/man-pages/man2/execve.2.html)

**Comparação & Testes**
- [Documentação Oficial NGINX](https://nginx.org/en/docs/)
- Testadores oficiais do subject (`cgi_tester`, `tester`) — usados durante o desenvolvimento para comparar comportamento com a referência da escola

### Como a IA Foi Usada Neste Projeto

Este projeto utilizou assistência de IA para:

1. **Consultoria Técnica** - Interpretação de RFC, decisões de compatibilidade C++98, padrões de arquitetura poll()
2. **Documentação** - Matrizes de conformidade RFC, diagramas de arquitetura, guias técnicos para cada módulo
3. **Debugging** - Análise de comportamento poll(), setup de variáveis de ambiente CGI, formatação de headers HTTP
4. **Automação de Testes** - Criação da bateria `tests/run_tests.py` (T01–T61), scripts CGI de demonstração, verificação de recursos e comparação com o tester da 42
5. **Code Review** - Verificação de conformidade C++98, correção de I/O não-bloqueante, gerenciamento de memória

A IA serviu como um consultor técnico e gerador de testes/frontend, enquanto os desenvolvedores mantiveram compreensão total e controle da implementação final.

---

## Licença

Projeto educacional para o currículo 42 da escola.

---

**"É aqui que você finalmente entende por que URLs começam com HTTP"** ✨
