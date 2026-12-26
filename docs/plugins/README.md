# Plugins de player

Um plugin conecta um player ou serviço (mpv, Plex, Crunchyroll…) ao reconhecimento de episódios. Ele **só observa**: diz quais
sessões existem, o que está tocando e quando cada sessão para. Quem decide se o episódio conta como assistido,
grava o histórico e atualiza o progresso é o app (`EpisodeRecognitionService`, ver `SERVICE.md`). Este guia
basta para escrever um plugin novo; [`mpv.md`](mpv.md), [`plex.md`](plex.md) e
[`crunchyroll.md`](crunchyroll.md) descrevem só os plugins existentes.

## Contrato (`src/application/recognition/IPlaybackPlugin.h`)

Todos os plugins seguem a mesma interface. A tela de Configurações, a inicialização e o log os conhecem só por ela.

```cpp
class IPlaybackPlugin {
    // obrigatório
    QString Id() const;                       // estável e único ("mpv", "plex"); vai para o histórico e as settings
    QString DisplayName() const;              // nome mostrado em todas as telas
    PluginSettingsSchema SettingsSchema() const; // precisa do campo Boolean "enabled" (PluginEnabledKey)
    void ApplySettings(const QVariantMap &values); // recebe os valores salvos; não faz pedidos
    void SetEnabled(bool enabled);            // liga (e tenta de novo depois de uma falha) ou desliga
    bool IsEnabled() const;
    PluginStatus Status() const;              // último estado conhecido, sem consultar o serviço
    void SetStatusChangedCallback(std::function<void()> callback);
    void Observe(IPlaybackObserver &observer); // começa a reportar sessões
    void TestConnection(std::function<void(const ConnectionTestResult &)> completion); // responde uma vez, sempre
    void Stop();                              // para timers/IPC/rede; pode ser chamado mais de uma vez

    // opcional: nullptr quando o plugin não tem
    IPluginAccount *Account();                // o plugin tem login
    IPluginOptionsSource *OptionsSource();    // o plugin tem campos com opções vindas do serviço
};
```

`PluginContractTests` roda as mesmas verificações em todos os plugins registrados.

### Ligar, desligar e estado

- `ApplySettings` só guarda os valores. `SetEnabled` vem sempre depois e é quem começa ou encerra os pedidos.
- Desligar encerra as sessões ativas e a observação. A conta e as opções continuam funcionando.
- A chave é salva e aplicada na hora, separada do resto do formulário (`PluginSettingsService::SetEnabled`).
- Um plugin com configurações ilegíveis fica desligado, e a tela bloqueia as opções para não apagar o que está salvo.

`Status()` devolve um `PluginStatus` com uma mensagem segura, já traduzida:

| `PluginStatusKind` | Significado |
| --- | --- |
| `Ready` | funcionando |
| `Connecting` | ainda sem resposta do serviço, ou login em andamento |
| `ActionNeeded` | depende da pessoa: conectar a conta, escolher o servidor, corrigir o executável |
| `Unavailable` | falha do serviço; o plugin tenta de novo sozinho |

O estado só vale com o plugin ligado; desligado, a tela mostra "Desligado". Cada mudança gera no log
`Plugin status: id=plex enabled=yes state=action-needed`, sem a mensagem, que pode conter nomes de conta ou servidor.

### Eventos de reprodução

Eventos que o plugin envia ao `IPlaybackObserver`:

| Evento | Quando |
| --- | --- |
| `onSessionStarted(session, candidate)` | uma sessão começou, ou a mesma sessão passou a outro episódio |
| `onSessionUpdated(sessionId, snapshot)` | a cada observação: posição, `Playing`/`Paused`, `observedAt` |
| `onSessionDetailsChanged(sessionId, details)` | só os metadados de exibição mudaram (título do episódio, duração…) |
| `onSessionStopped(sessionId, reason)` | a sessão acabou: `Closed`, `Ended`, `Unavailable` ou `Replaced` |

Regras do contrato:

- **Identidade**: `PlaybackSessionId::create(pluginId, chave)`. A chave deve ser única dentro do plugin
  (o Plex usa `servidor:sessionKey`; o mpv, o nome do *pipe*, com um número por arquivo nas janelas abertas por fora).
- **Episódio**: `EpisodeCandidate::create(título, mediaId, temporada, episódio, confiança)`. Mande o título
  como o player o vê; o app associa à biblioteca. Se o plugin já conhece a mídia (o mpv abre arquivos da
  biblioteca), mande o `mediaId`. A confiança vai de 0 a 1 e é comparada com o mínimo de 0,8.
- **Filme ou especial sem número inteiro**: use `EpisodeCandidate::create(EpisodeCandidateData)` com `episode` vazio.
  Preencha `isMovie` para filmes, `specialLabel` com o número original ("13.5", "SP1") e `specificTitles` com os títulos
  que podem ser os da própria obra. Nunca invente um número: o app decide se o item é uma obra de 1 episódio.
- **Duração**: mande `details.durationSeconds` assim que souber. Sem ela, um item que exige porcentagem da duração não
  altera o progresso. Registre no log o valor recebido, ou `unknown`.
- **Tempo**: o app soma o tempo contínuo pelos `observedAt` dos *snapshots*. Pausa não conta, e um
  intervalo acima de **60 s** entre dois *snapshots* conta como 60 s. Então reporte pelo menos a cada 60 s
  enquanto toca, e não mais que ~1 vez por segundo.
- **Nada de decisões**: o plugin nunca mexe em progresso, histórico ou AniList, e nunca registra *tokens* no
  log (use mensagens seguras em `ConnectionTestResult::safeMessage`).
- **Assíncrono sem bloquear**: espera e repetição usam a função `schedule(delayMs, callback)` recebida nas
  dependências (`QTimer` em produção, imediata nos testes), nunca `sleep`.

## Configurações

`SettingsSchema()` declara os campos, com rótulo, descrição, *default*, mínimo/máximo e opções. A página do plugin
mostra o formulário sozinha, e o `PluginSettingsService` valida, grava em `plugin_setting` e guarda os `Secret` no
Credential Manager (`IPluginSecretStore`, nunca expostos à tela). Os valores salvos chegam ao plugin por
`ApplyPluginSettings` (`src/app/RecognitionComposition.cpp`), na inicialização e a cada "Salvar" dele.

| Tipo | Valor |
| --- | --- |
| `Text`, `Number`, `Boolean`, `Selection` | valor simples; `Selection` traz as opções no próprio schema |
| `Secret` | só escrita; fica no Credential Manager |
| `RemoteSelection` | id de uma opção vinda do serviço |
| `RemoteMultiSelection` | ids separados por vírgula |

### Opções vindas do serviço (`IPluginOptionsSource.h`)

- `LoadOptions(key, values, completion)` recebe os valores **na tela**, salvos ou não, e devolve as opções ou uma
  mensagem segura.
- `dependsOn` diz de qual campo as opções dependem. Trocar esse campo esvazia o dependente e carrega as opções de novo.
- A tela pede as opções quando a página abre, quando a conta conecta e em "Tentar de novo". Respostas atrasadas são
  descartadas por ela.
- Uma escolha salva que o serviço não lista mais continua marcada, como "Indisponível no momento".

## Conta (`src/application/recognition/IPluginAccount.h`)

`Account()` devolve estado (`Disconnected`, `Connecting`, `Connected`, `NeedsLogin`, `Unavailable`), nome da conta,
mensagem segura, `ConnectAccount`, `CancelConnect` e `DisconnectAccount`. `PluginAccountSection.qml` mostra a seção sem
saber de qual serviço se trata; textos específicos vêm em `SafeMessage()`. O plugin registra o próprio
`SetChangedCallback` da conta e repassa a mudança pelo `SetStatusChangedCallback`.

## Tela

`PluginSettingsController` monta a lista e a página só com as interfaces acima, e `PluginSettingsForm` cuida do
formulário. Um plugin novo não exige mudança em controller nem em QML.

| Arquivo | Papel |
| --- | --- |
| `PluginSettingsScreen.qml` | lista de plugins e regras de reconhecimento, ou a página do plugin aberto |
| `PluginListRow.qml` | nome, estado, "Alterações não salvas" (só quando algum valor difere do salvo) e chave |
| `PluginPage.qml` | estado, conta, opções, "Testar conexão", "Descartar" e "Salvar", sempre nesta ordem; o foco do teclado vai para "Plugins" ao abrir e volta à linha ao fechar |
| `PluginRemoteOptions.qml` | opções vindas do serviço |

## Como adicionar um plugin

1. Implementar `IPlaybackPlugin` em `src/infrastructure/recognition/<player>/`, recebendo as dependências
   (transporte/HTTP, `schedule`, `clock`, `log`) por uma struct, para poder testar com versões falsas. Declarar o campo
   `enabled` no schema e, se for o caso, devolver `Account()` e `OptionsSource()`.
2. Registrar em `createRecognitionContext` com uma função de criação e `RegisterPlugin`. As configurações, a tela, o
   histórico e o log passam a funcionar sem outra mudança.
3. Incluir o plugin em `PluginContractTests` e escrever testes próprios em `tests/unit/`, com transporte/HTTP falso e
   respostas gravadas em `tests/fixtures/`. Cubra pelo menos: início, atualização e fim de sessão; troca de episódio na
   mesma sessão; player indisponível; cada estado; e que nenhum segredo aparece em mensagens.
4. Usar `Q_DECLARE_TR_FUNCTIONS` e `tr("…")` com o texto literal: o `lupdate` não encontra textos passados por uma
   função auxiliar. Depois, rodar `update_translations`.
5. Atualizar `SERVICE.md` (§ Reconhecimento de episódios) e criar `docs/plugins/<player>.md` com o que for
   específico do serviço (endpoints, eventos, limites).
