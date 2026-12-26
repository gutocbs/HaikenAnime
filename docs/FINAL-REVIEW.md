# Revisão final — reconhecimento de episódios e plugins

**Data:** 2026-12-26 · **Intervalo revisado:** `2fa8edb..ffcc0f0` (68 commits, 181 arquivos)

## Resumo

As mudanças seguem a arquitetura e as convenções do projeto, e todas as validações automatizadas passaram. Não há
achado crítico nem alto. A revisão encontrou 8 achados no código de produção: 2 médios e 6 baixos. P1 a P6 foram
corrigidos depois dela, no mesmo dia; P7 e P8, opcionais, continuam abertos.

Nos testes, 4 casos eram redundantes e foram removidos. Um quinto, que procurava texto no `.qml`, passou a verificar
a tela carregada. Essas mudanças já estão no `master` local.

## Escopo

- **Incluído:** plugin do Crunchyroll e sua bridge em Rust; filmes e especiais sem número; interface comum dos
  plugins (mpv, Plex, Crunchyroll) e a nova tela; mpv aberto fora do Haiken; títulos alternativos no nome do arquivo;
  logs; documentação; testes dessas áreas.
- **Excluído:** áreas que o intervalo não alterou, exceto quando um teste repete um problema encontrado aqui;
  `docs/code-review/`, que não foi alterado.
- **Autorização:** a revisão e a remoção de testes foram pedidas diretamente. Código de produção: só leitura.

## Validações

| Validação | Estado | Resultado |
| --- | --- | --- |
| Build MinGW Debug e CTest em `ffcc0f0` | passou | 92 de 92 suítes |
| Build MinGW Debug e CTest depois das mudanças nos testes | passou | 92 de 92 suítes |
| `cargo test --locked` da bridge | passou | nenhuma falha |
| Traduções (`.ts`) | passou | nenhuma entrada `unfinished` ou `obsolete` nos dois idiomas |
| Lint e análise estática | não executado | o projeto não define um comando para isso |
| Aplicativo aberto, com mpv, Plex e Crunchyroll reais | não executado | exige contas, players e o banco reais |
| Pacote de release | não executado | fora do pedido |

## Resultados por área

- **Arquitetura:** as dependências entre camadas estão corretas, e a tela de plugins não conhece plugin específico.
- **Persistência:** a migração 27 é nova, preserva o histórico e tem teste com dados da versão 26.
- **Segurança:** não foram encontrados tokens nem credenciais nos logs.
- **Logs:** mensagens e níveis são coerentes, com as lacunas de P1 e P3 e o ruído de P5.
- **Documentação:** `SERVICE.md` e `docs/plugins/` correspondem ao código lido.

## Achados no código de produção

Todos vêm da leitura do código; nenhum foi reproduzido no aplicativo. Os locais e o texto de cada achado descrevem
`ffcc0f0`, antes das correções. Cada correção de P1 a P5 começou por um teste que falhava.

### P1 — Falha ao guardar o login do Crunchyroll não deixa registro
- **Situação:** corrigido em `72e358a`.
- **Categoria / severidade / confiança:** logs · média · alta
- **Local:** `src/infrastructure/recognition/crunchyroll/CrunchyrollAccount.cpp:35`, `:151` e `Store`
- **Observado:** o erro ao ler ou gravar o segredo é descartado. Em `Resume`, o retorno de `Store` também é ignorado:
  se a gravação falhar, o token antigo continua em memória, enquanto `UpdateSession` mantém o novo.
- **Impacto:** o usuário pode precisar entrar de novo sem que o log explique o motivo.
- **Recomendação:** registrar a falha, sem o valor do segredo, e tratar `Resume` como `UpdateSession`.
- **Risco da mudança:** baixo. Falta teste para a gravação que falha.

### P2 — Script do mpv pode ficar instalado depois de desligar a opção
- **Situação:** corrigido em `51c48eb`. A remoção é tentada de novo a cada início e a cada vez que as configurações são salvas.
- **Categoria / severidade / confiança:** tratamento de erro · média · alta
- **Local:** `src/infrastructure/recognition/mpv/MpvPlugin.cpp:128`
- **Observado:** `windowsActive_` vira `false` antes de `Remove`. Se a remoção falhar, há só uma linha no log e ela
  não é tentada de novo.
- **Impacto:** o script permanece na pasta do mpv, e a tela não avisa.
- **Recomendação:** manter a remoção pendente ou mostrar a falha no status do plugin.
- **Risco da mudança:** baixo a médio, porque altera o ciclo de ligar e desligar.

### P3 — Falha ao ler a biblioteca no reconhecimento não é registrada
- **Situação:** corrigido em `88adefb`.
- **Categoria / severidade / confiança:** logs · baixa · alta
- **Local:** `src/application/recognition/EpisodeRecognitionService.cpp:16`,
  `src/application/recognition/LocalPathEpisodeIdentifier.cpp:12`
- **Observado:** `error` é preenchido e descartado. O comportamento alternativo é seguro e testado.
- **Impacto:** um episódio sem associação por falha no banco parece um título desconhecido.
- **Recomendação:** registrar a falha.
- **Risco da mudança:** baixo.

### P4 — Segundo teste de conexão do Crunchyroll descarta o primeiro
- **Situação:** corrigido em `8fc02b8`.
- **Categoria / severidade / confiança:** contrato · baixa · alta
- **Local:** `src/infrastructure/recognition/crunchyroll/CrunchyrollPlugin.cpp:138`
- **Observado:** `IPlaybackPlugin` promete responder sempre uma vez, mas um segundo pedido sobrescreve o primeiro.
- **Impacto:** pequeno hoje: só ocorre ao sair da página e voltar durante o teste, e a tela já ignora o primeiro.
- **Recomendação:** encerrar o teste anterior antes de guardar o novo e cobrir o caso em `PluginContractTests`.
- **Risco da mudança:** baixo.

### P5 — Falha ao selecionar o servidor Plex se repete no log
- **Situação:** corrigido em `0fedf8b`.
- **Categoria / severidade / confiança:** logs · baixa · alta
- **Local:** `src/infrastructure/recognition/plex/PlexPlugin.cpp:344`, `:357`, `:370`
- **Observado:** enquanto o servidor não é encontrado, cada consulta (15 s por padrão) grava a mesma linha. As
  consultas de sessão já evitam essa repetição.
- **Impacto:** ruído no log.
- **Recomendação:** registrar só quando o motivo mudar.
- **Risco da mudança:** baixo.

### P6 — Comentário desatualizado
- **Situação:** corrigido em `dcc5d8c`.
- **Categoria / severidade / confiança:** documentação · baixa · alta
- **Local:** `src/infrastructure/recognition/crunchyroll/CrunchyrollPlaybackTracker.h:42`
- **Observado:** diz que filmes e especiais não são informados, mas agora são.
- **Impacto:** pode induzir a erro quem mantiver o código.
- **Recomendação:** corrigir o comentário.
- **Risco da mudança:** nenhum.

### P7 — Dados do Crunchyroll lidos e nunca usados
- **Situação:** aberto (opcional).
- **Categoria / severidade / confiança:** simplificação · baixa · alta
- **Local:** `sequenceNumber` e `fullyWatched` em `CrunchyrollTypes.h` e `CrunchyrollBridgeClient.cpp`
- **Observado:** só `CrunchyrollBridgeClientTests::historyIsParsed` usa esses campos.
- **Impacto:** código sem função.
- **Recomendação:** remover do C++ ou registrar por que ficam.
- **Risco da mudança:** baixo; o protocolo da bridge pode continuar igual.

### P8 — Métodos públicos usados só por testes
- **Situação:** aberto (opcional).
- **Categoria / severidade / confiança:** simplificação · baixa · alta
- **Local:** `PlaybackObservationService::isObserving/accumulatedPlayback`, `PlexPlugin::isPolling/server/lastError`,
  `PluginSettingsForm::schemaId`, `RecognitionContext::warnings`
- **Observado:** a produção não os consulta. Parte existia antes deste intervalo.
- **Impacto:** interface maior que o necessário.
- **Recomendação:** só mexer junto com outra mudança na área; vários testes dependem deles.
- **Risco da mudança:** médio para pouco ganho.

## Testes

### Alterados

Antes de cada remoção, quebrei de propósito o comportamento protegido e confirmei que outro teste também falha. As
quebras foram desfeitas.

| Teste | Decisão | Garantia que permanece |
| --- | --- | --- |
| `CrunchyrollPluginTests::pluginExposesItsAccount` | removido | `declaresItsSettings` faz a mesma verificação |
| `RecognitionCompositionTests::plexWithoutASavedSwitchStaysEnabled` | removido | `savedPlexSettingsAreObservedOnStartup` e outros três falham se o Plex deixar de vir ligado |
| `QmlRecognitionStructureTests::recognitionScreenLoadsWithController` | removido | `QmlScreensLoadTests::historyDescribesMoviesAndSpecials` mostra a tela com linhas e falha em avisos |
| `QmlRecognitionStructureTests::nowWatchingScreenLoadsWithController` | removido | `QmlScreensLoadTests::nowWatchingDescribesMoviesAndSpecials` mostra a tela e falha em avisos |
| `QmlRecognitionStructureTests::secretInputIsPasswordAndStartsEmpty` | reescrito | abre a página, confere o campo vazio com segredo salvo e o texto digitado oculto |

O risco de regressão é baixo. As remoções perdem apenas a indicação mais direta de qual comportamento quebrou.

### Mantidos, com ressalva

- **T1 — Regras gerais que procuram texto no QML.** `qmlHasNoTimersNetworkOrPlayerParsing`,
  `qmlNeverDisplaysSecretsOrUsesNativeButtons` e `recognitionTextsDoNotNamePlugins` contrariam o `AGENTS.md`
  ("nunca procurando texto no arquivo `.qml`"). O `SERVICE.md`, porém, descreve as duas primeiras como guardas
  intencionais. Nenhum outro teste cobre essas regras. **Decisão:** mantidas, com a exceção registrada no `AGENTS.md`.
- **T2 — Cópias de texto do QML fora do intervalo.**
  `HomeScreenControllerTests::fullMediaDetailsPanelProvidesSafeInteractiveDetails` e
  `QmlStructureTests::languageSelectionUsesBackendOptionsAndStartupInstallsBeforeQml` verificam o texto do código, não
  o comportamento. O ideal é substituí-los por testes que carregam a tela; removê-los agora deixaria lacunas.
- **T3 — `CrunchyrollPluginTests::disabledPluginMakesNoRequest`.** A lista de pedidos é limpa depois de `Observe`,
  então um pedido feito nesse momento passaria despercebido. Reforçar.
- **T4 — `PlexPluginTests::serverTokenNeverAppearsInLogs`.** O teste não conecta a função de log do plugin e só vê
  mensagens diretas do Qt. `logsSessionLifecycleWithoutTokens` cobre o log real, mas não o caso 401. Reforçar.
- **T5 — `MpvPluginTests::sessionStartsOnlyAfterIpcConnects`.** O nome promete uma ordem que o teste não verifica;
  `sessionWithoutIpcIsNeverReported` é quem protege a regra. Renomear ou unir.
- **T6 — `LocalMediaResolverTests::matchesAlternativeTitle` e `matchesPersistedSynonym`.** Exercitam o mesmo caminho;
  o segundo é mais completo. São anteriores a este intervalo.

## Comportamento a preservar

- Filme ou obra de um episódio nunca é concluído só pelo tempo mínimo.
- Especial nunca avança o progresso da série.
- Desligar um plugin encerra a sessão uma única vez e para os pedidos.
- Fechar o aplicativo mantém o script do mpv; desligar a opção o remove.
- Token e segredo não aparecem em log nem na tela.

## Depois da revisão

- P1 a P6 corrigidos e T1 decidido. A suíte completa passou depois das correções (92 de 92).
- A correção de P2 fez três suítes apagarem o script do mpv do computador. Ele foi recolocado, e os testes agora usam uma
  pasta de teste (`30ec388`, `810930f`).
- Continuam abertos: P7 e P8 (opcionais) e as ressalvas T2 a T6. O teste com mpv, Plex e Crunchyroll reais não foi feito.
