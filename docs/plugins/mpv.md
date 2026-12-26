# Plugin mpv

`src/infrastructure/recognition/mpv/` — `MpvPlugin`, `MpvSessionReporter`, `MpvWindowWatcher`, `MpvWindowScriptFile`,
`MpvIpcClient`, `QtLocalSocketMpvTransport`.
Contrato geral: [`README.md`](README.md).

## Comportamento

- Sempre reconhece o mpv **aberto pelo HaikenAnime** ("Assistir" na Home, com o plugin habilitado). O mpv aberto
  por fora só é reconhecido com a opção `recognizeWindows` (ver "Janelas abertas por fora").
- `launchEpisode` inicia `mpv --input-ipc-server=\\.\pipe\haikenanime-mpv-<uuid> -- <arquivo>` sem esperar o
  processo. O episódio já vem da biblioteca, com `mediaId` e confiança 1.
- Conecta ao *named pipe* com até **60 tentativas a cada 250 ms** (~15 s, porque o mpv demora no primeiro
  uso). Se não conectar, a sessão é descartada sem erro para o usuário, só com uma linha no log.
- A sessão começa (e o tempo passa a contar) quando o IPC conecta. Observa `pause`, `time-pos`, `path`,
  `media-title` e `duration`. `time-pos` vira *snapshot* no máximo 1×/s; `media-title`/`duration` viram
  `onSessionDetailsChanged`.
- O log registra a duração quando ela chega (`duration=…s`), ou `duration=unknown` no fim se ela nunca chegou.
- Fim: `end-file` com `eof` → `Ended`; `error` → `Unavailable`; `redirect` ou troca de `path` → `Replaced`;
  `stop`/`quit`, evento `shutdown` ou desconexão → `Closed`. Abrir outro episódio pelo app encerra a sessão
  anterior como `Replaced`.

## Janelas abertas por fora

O mpv só pode ser observado se abrir um canal IPC. Com `recognizeWindows` ligada, o plugin instala o script
[`haikenanime.lua`](../../resources/mpv/haikenanime.lua), que o mpv carrega sozinho e que faz cada janela abrir o pipe
`haikenanime-mpv-window-<pid>`.

- **Script** (`MpvWindowScriptFile`): fica em `scripts/` dentro de `MPV_HOME`, senão de `portable_config` ao lado do
  executável, senão de `%APPDATA%\mpv`. É instalado ao ligar a opção e a cada início, e removido ao desligar a opção ou o
  plugin. Com um dos dois desligado, a remoção é tentada de novo a cada início e a cada vez que as configurações são
  salvas, exceto se elas não puderem ser lidas. Fechar o app não o remove. Um arquivo de mesmo nome sem a assinatura
  `-- HaikenAnime:` na primeira linha não é sobrescrito nem apagado.
- **Busca** (`MpvWindowWatcher`): a cada 3 s procura pipes novos e se conecta. Acompanha várias janelas ao mesmo tempo.
- **Sessões**: uma por arquivo aberto na janela (`file-loaded`), então playlists funcionam. `end-file` encerra a sessão e
  mantém a conexão.
- **Episódio** (`LocalPathEpisodeIdentifier`): a associação da biblioteca pelo caminho; senão, o nome do arquivo comparado
  com o catálogo, como no Plex.
- **Todo vídeo local vira uma sessão**, mesmo sem anime correspondente: aparece em "Assistindo agora" com o título lido do nome
  do arquivo (ou o próprio nome), entra no histórico sem associação e não muda o progresso. Endereços da internet são ignorados.

Limites: uma janela aberta antes de instalar o script só é reconhecida depois de reaberta; um mpv que já tem
`input-ipc-server` próprio mantém o dele e não é reconhecido; programas com mpv embutido ou outra pasta de configuração não
carregam o script; o HaikenAnime precisa estar aberto.

## Configurações

| Campo | Tipo | Padrão | Uso |
| --- | --- | --- | --- |
| `enabled` | Boolean | `false` | se desligado, "Assistir" abre no programa padrão, sem reconhecimento |
| `executablePath` | Text (obrigatório) | `mpv` | programa usado; "Testar conexão" verifica se ele existe |
| `recognizeWindows` | Boolean | `false` | reconhece também o mpv aberto fora do app; instala o script |

## Estados

| Estado | Quando |
| --- | --- |
| `Ready` | o executável existe e o script está como a opção pede |
| `ActionNeeded` | o executável não foi encontrado, ou o script não pôde ser instalado ou removido |

É verificado ao aplicar as configurações, ao ligar e em "Testar conexão".

## Protocolo (mpv JSON IPC)

Fontes: [ipc.rst](https://github.com/mpv-player/mpv/blob/master/DOCS/man/ipc.rst),
[input.rst](https://github.com/mpv-player/mpv/blob/master/DOCS/man/input.rst),
[manual](https://mpv.io/manual/stable/#json-ipc).

- Uma mensagem JSON em UTF-8 **por linha**. O mpv pode mandar UTF-8 inválido, e o cliente filtra antes de
  interpretar. Eventos podem chegar antes das respostas; as respostas seguem a ordem dos comandos
  (`request_id` volta igual).
- `{"command": ["observe_property", <id>, "time-pos"]}` → eventos
  `{"event": "property-change", "id": <id>, "name": "time-pos", "data": 52.0}` até a conexão fechar.
- Eventos de ciclo de vida: `start-file`, `file-loaded`, `end-file` (`reason`: `eof`, `stop`, `quit`, `error`,
  `redirect`, `unknown`) e `shutdown`. Campos desconhecidos são ignorados.
