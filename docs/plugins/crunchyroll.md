# Plugin Crunchyroll

`src/infrastructure/recognition/crunchyroll/` (C++) e `tools/crunchyroll-bridge/` (Rust). Contrato geral:
[`README.md`](README.md).

> O Crunchyroll não oferece API pública. A bridge usa [`crunchyroll-rs`](https://github.com/crunchy-labs/crunchyroll-rs),
> que fala com a API privada do site. Ela pode mudar ou ser bloqueada sem aviso, e o uso pode contrariar os termos
> do serviço. O plugin só lê o histórico: não baixa nem toca vídeos e não escreve na conta.

## Comportamento

- Lê os 20 itens mais recentes do histórico do perfil conectado a cada **30 s** (configurável de 15 a 60 s). Vale para
  qualquer aparelho, enquanto o HaikenAnime está aberto.
- A primeira leitura é uma **referência**: o que já estava no histórico não conta. A exceção é o item reproduzido há
  até 75 s, que aparece logo em "Assistindo agora". O tempo só passa a contar a partir dessa leitura.
- Depois dela, só a **mudança da posição** do vídeo prova reprodução. A data do item, sozinha, não prova.

| Situação | Condição | Evento |
| --- | --- | --- |
| Início | a posição de um item mudou, surgiu um item mais novo que a referência, ou a primeira leitura trouxe um item de até 75 s atrás | `onSessionStarted` e `Playing` |
| Reprodução | avanço coerente com o tempo passado (até 2×, com folga de 30 s) | `Playing` |
| Pausa | 75 s sem mudança | `Paused`, com a hora da última mudança |
| Salto manual | recuo ou avanço incoerente | `Paused` com a hora da última mudança, depois `Playing` |
| Troca | outro item mudou por último | `onSessionStopped(Replaced)` e novo início |
| Fim | 300 s sem mudança | `onSessionStopped(Closed)` |

- Identidade da sessão: `contentId:início`. Voltar ao mesmo item em até 6 h, na mesma execução, reaproveita a chave
  e não gera um segundo registro.
- O episódio vai como título da série, temporada e número, com confiança **0,9**.
- **Filmes** vão sem número, com `isMovie`. **Especiais** e números não inteiros vão sem número, e os itens da temporada 0 nunca
  valem como o episódio de mesmo número da série: levam o número original em `specialLabel` e os títulos da temporada e do episódio em `specificTitles`. A conversão fica em
  uma só função, `CandidateFor`. Só um item de tipo desconhecido ou sem título não é reportado.
- Um filme que o Crunchyroll lista como **episódio com número inteiro** é tratado como episódio.
- A duração vem do próprio histórico; o log da sessão mostra o valor recebido.
- Dois aparelhos tocando ao mesmo tempo no mesmo perfil não são distinguidos: vale o item mais recente.

## Conta

- **Conectar** abre o site do Crunchyroll em uma janela. Depois de entrar e escolher o perfil, a pessoa fecha a janela.
  A senha é digitada no próprio site e não passa pelo HaikenAnime.
- A sessão (token, ID do aparelho, ID e nome do perfil) fica em um único segredo do Credential Manager. Ela é retomada
  quando o app abre. Não se sabe por quantos dias o Crunchyroll a aceita; quando deixar de aceitar, a tela pede um novo
  login.
- Para observar **outro perfil**, desconecte e entre de novo. Se a sessão voltar com um perfil diferente do guardado,
  nada é observado até um novo login.
- **Desconectar** apaga o segredo do computador, mas não encerra a sessão no Crunchyroll. Para isso, procure o
  gerenciamento de dispositivos nas configurações da conta, no site.

## Configurações

| Campo | Tipo | Padrão | Uso |
| --- | --- | --- | --- |
| `enabled` | Boolean | `true` | liga a observação; sem conta conectada, nada é consultado |
| `pollSeconds` | Number (15–60) | 30 | intervalo de consulta |

"Testar conexão" lê o histórico uma vez e mostra o perfil, sem alterar a referência nem as sessões.

## Estados

| Estado | Quando |
| --- | --- |
| `Ready` | conta conectada |
| `Connecting` | janela de login aberta |
| `ActionNeeded` | sem conta, ou o login precisa ser refeito |
| `Unavailable` | rede, bloqueio, bridge ausente ou formato inesperado (ver "Falhas") |

## Falhas

| Falha | Reação |
| --- | --- |
| Rede ou prazo de 30 s | dobra a espera, até 5 min; na 3ª seguida, encerra a sessão como `Unavailable` |
| Limite de pedidos / bloqueio | encerra a sessão e espera 5 min / 15 min |
| Login recusado | tenta de novo após 60 s; se persistir, para e pede novo login |
| Resposta em formato inesperado | após 3 seguidas, avisa que é preciso atualizar e tenta a cada 30 min |
| Bridge encerrou | reinicia após 5, 30 e 120 s; na 4ª queda em 10 min, para |
| Bridge ausente ou de outra versão | para, com aviso nas configurações |

Salvar as configurações, conectar de novo ou reabrir o app faz o plugin tentar outra vez.

## Logs

O plugin escreve na categoria `Application` do log do app, em linhas que começam com `Crunchyroll`:

| Linha | Quando |
| --- | --- |
| `recognition enabled: account=… poll=…` / `recognition disabled` | ao abrir o app ou salvar as configurações |
| `login accepted` | a sessão guardada foi aceita |
| `history: items=… latest=… episode=… position=… played=…s ago` | o item mais recente mudou desde a última leitura |
| `session started` / `paused` / `resumed` / `stopped` | cada mudança em "Assistindo agora" |
| `item not reported` | item de tipo desconhecido (`unknown-kind`) ou sem título (`no-title`) |
| `request failed: <motivo> next=<espera>` | falha, com a espera até a próxima tentativa |

Tokens, IDs da conta e nome do perfil nunca são escritos.

## Bridge

Processo separado, procurado só ao lado do `HaikenAnime.exe` (`crunchyroll-bridge.exe`). O app o inicia no primeiro
pedido; ele termina com `shutdown` ou quando a entrada padrão fecha. A janela de login exige o Microsoft Edge WebView2,
incluído no Windows 11, e usa uma pasta de dados temporária em modo anônimo.

Uma mensagem JSON por linha, em UTF-8:

```json
{"id":2,"method":"resume","params":{"session":{"token":"…","deviceId":"…"}}}
{"id":2,"result":{"session":{"token":"…","deviceId":"…"},"profile":{"id":"…","name":"…"}}}
{"id":3,"error":{"code":"network"}}
```

| Método | Resultado |
| --- | --- |
| `hello` | `protocol` (`1`) e `version` |
| `login` | `session` e `profile`, quando a janela fecha |
| `cancelLogin` | fecha a janela; o `login` pendente responde `login_cancelled` |
| `resume` | `session` e `profile` |
| `history` | `items` e `session` (`null` se o token não mudou) |
| `shutdown` | encerra o processo |

Erros: `login_cancelled`, `webview_unavailable`, `not_authenticated`, `unauthorized`, `network`, `rate_limited`,
`blocked`, `invalid_response`, `internal`. Nenhum leva texto livre, para que dados da conta não cheguem ao log.
Uma mudança incompatível aumenta `PROTOCOL_VERSION` (Rust) e `CrunchyrollBridgeClient::ProtocolVersion` (C++).

**Não usar** `login_with_refresh_token*`: a sessão criada assim é recusada na renovação (HTTP 400).

### Compilar

O CMake e os testes em C++ não dependem do Rust. Para compilar a bridge, instale o [Rust](https://rustup.rs) com o
alvo MSVC e o `cargo-about`, e indique a pasta do executável do app:

```powershell
cargo install cargo-about --locked --features cli
powershell -ExecutionPolicy Bypass -File scripts/build-crunchyroll-bridge.ps1 -OutputDir cmake-build-debug
```

`scripts/build-release.ps1` faz isso sozinho e, sem o `cargo` ou o `cargo-about`, para antes de compilar. O script da
bridge gera também `crunchyroll-bridge-licenses.html`, com as licenças das bibliotecas incluídas.
