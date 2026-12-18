# MacBar 2.6.0

Barra superior e Dock no estilo do macOS para Windows 10 e 11.

O app é nativo (C++/Win32 + GDI+). Não usa .NET, Electron nem WebView, e não precisa de instalação: é um único `.exe`.

## Download

O `MacBar.exe` é compilado automaticamente a cada atualização da `main` e fica na página **Releases** do repositório (release "latest"). Também aparece como artefato na aba **Actions**.

## Novidades da versão 2.6.0

Varredura geral de usabilidade: os menus se comportam do mesmo jeito em todo o app.

- **Bandeja de ícones ocultos não fecha ao clicar**: com o botão esquerdo ou direito num ícone, o app abre a janela ou o menu dele e a lista **continua aberta** até você clicar fora. Clicar em outro ícone da lista troca para ele. Esc fecha a lista.
- **Menus de opções abrem onde você clicou**: o clique chega ao app com a posição exata do ponteiro.
- **Clicar em algo da barra com um menu aberto vale de primeira**: ícones da bandeja, busca e Central de Controle. No Dock, clicar em outro ícone com o menu aberto também funciona, e o botão direito abre o menu do outro ícone.
- **Preferências abrem junto de onde você clicou**: pelo Dock, em cima do ponteiro; pelo botão de configurações da Central de Controle, como submenu ao lado do painel (que continua aberto).

## Novidades da versão 2.5.0

- **A Central de Controle não fecha mais ao abrir Wi-Fi ou Bluetooth**: a lista de redes/dispositivos abre como um submenu ao lado do painel (à esquerda; à direita se faltar espaço), e o painel continua aberto. Antes o painel sumia e a lista ficava solta no meio da tela.
  - Conectar, desconectar e ligar/desligar mantêm tudo aberto.
  - **Clicar fora** fecha o submenu e o painel juntos. **Esc** fecha só o submenu; um segundo Esc fecha o painel. Clicar em outra parte do painel só fecha o submenu.
  - A pílula (Wi-Fi/Bluetooth) fica destacada enquanto o submenu está aberto.
- **Setas animadas que apontam para onde a janela abre**:
  - A seta **^** da bandeja gira suavemente para **v** quando o menu abre para baixo, e volta para **^** ao fechar.
  - As pílulas Wi-Fi e Bluetooth ganharam uma seta que gira de **>** para **<** (direção do submenu) e volta ao fechar.

## Novidades da versão 2.4.0

- **Animações mais fluidas, no estilo macOS**:
  - Menus e submenus aparecem com fade e um leve deslize, e somem suavemente ao fechar. A Central de Controle também.
  - O Dock esconde e mostra com curva suave (ease in-out), e a ampliação dos ícones acompanha a mesma curva.
  - Apps recém-abertos "crescem" no Dock em vez de aparecer de uma vez.
  - O salto do ícone ao abrir um app agora é uma parábola com gravidade, e cada salto é um pouco menor.
- **Arrastar no Dock**: segure e arraste um app fixado para reordená-lo; solte bem acima do Dock para removê-lo. A ordem vale para todos os monitores.

## Novidades da versão 2.3.3

- **Dock e barra acessíveis em apps em tela cheia (corrigido, inclusive com vários monitores)**: antes, com um app em tela cheia no monitor, o Dock e o gatilho da borda inferior eram desligados. Agora o Dock continua escondido, mas sobe por cima do app quando o ponteiro encosta na borda de baixo **daquele monitor**. O ponteiro é vigiado só enquanto há tela cheia, sem depender da ordem das janelas.
- **Barra superior em tela cheia**: encoste o ponteiro no topo do monitor e ela desce; ao sair (sem menu aberto) ela some de novo, como no macOS.

## Novidades da versão 2.3.2

- **Clicar em ícones da bandeja não fecha mais o MacBar**: quando um app removia ou trocava o próprio ícone logo após o clique (muito comum), a memória era liberada enquanto a barra ou o menu de ícones ocultos ainda a usavam. Agora os itens removidos só são liberados alguns segundos depois, nunca com um menu aberto.
- **Menus dos apps da bandeja abrem embaixo da barra superior**, e não mais na borda inferior da tela. Os apps descobrem onde fica a "barra de tarefas" de três jeitos, e o MacBar responde a todos com a barra dele:
  - o retângulo da janela `Shell_TrayWnd` (e da filha `TrayNotifyWnd`);
  - `SHAppBarMessage(ABM_GETTASKBARPOS)`;
  - `Shell_NotifyIconGetRect`. Para ícones do menu de ocultos, a resposta é a posição da setinha.

## Novidades da versão 2.3.1

- **Clique na mídia abre o app certo de forma consistente**: a busca agora considera o ID do app gravado na janela (Firefox e apps instalados pelo navegador), janelas em outras áreas de trabalho virtuais e a aba com o título da música. Se o app estiver só na bandeja (Spotify, Discord...), ele é reaberto e mostra a janela. A troca de primeiro plano também ficou mais robusta.
- **A Central de Controle mostra a mídia que está tocando de fato**: se a sessão "atual" do Windows estiver pausada e outra estiver tocando, vale a que toca.
- **Barras de "Tocando" animadas**: quatro barras sobem e descem em alturas aleatórias com movimento de mola suave. A animação só roda com o painel aberto e a mídia tocando, e cada quadro redesenha apenas a área das barras.

## Novidades da versão 2.3

- **Dock em todos os monitores**: cada monitor tem o seu Dock, com os mesmos apps. Nos monitores secundários ele fica escondido e aparece quando o ponteiro encosta na borda de baixo daquele monitor.
  - Em **Preferências → Vários monitores** dá para escolher: mostrar ao encostar na borda (padrão), usar o mesmo modo do monitor principal ou deixar o Dock só no principal.
- **Barra superior espelhada (opcional)**: com **Espelhar a barra superior** ligado, os outros monitores ganham uma cópia da barra. Ela mostra o mesmo app ativo, relógio e ícones, e os menus abrem no monitor onde você clicou. Vem desligado.
- **Monitores com escalas diferentes**: menus, pré-visualizações, Central de Controle e busca usam a escala (DPI) do monitor em que aparecem.
- **Tela cheia por monitor**: um jogo ou vídeo em tela cheia esconde a barra e o Dock só do monitor onde ele está.
- Conectar, desconectar ou reorganizar monitores recria tudo sozinho.

## Novidades da versão 2.2

- **Wi-Fi com conexão direta**: clicar numa rede conecta na hora. O menu continua aberto mostrando "Conectando…" até o Windows confirmar, ou mostra a falha.
  - Redes protegidas novas pedem a senha uma única vez.
  - No Windows 11 24H2+, listar as redes próximas exige a permissão de Localização. O menu agora tem o botão **Permitir Localização para o MacBar**, que liga a permissão do seu usuário para apps da área de trabalho. Enquanto isso, as **redes conhecidas** já aparecem e conectam direto.
- **Bluetooth com conexão direta**: clicar num fone ou caixa de som conecta ou desconecta sem abrir as Configurações, pelo mesmo mecanismo do botão "Conectar" do painel de Som do Windows.
  - Controles, teclados e mouses só se conectam quando o próprio dispositivo inicia a conexão, então o menu avisa para ligá-lo.
- **Ícones ocultos da bandeja**: a setinha **^** na barra abre a lista dos apps com ícone oculto. Clique com o botão esquerdo para abrir o app e com o direito para ver as opções dele, como na bandeja do Windows.
  - Quais ícones ficam na barra e quais ficam ocultos segue a mesma escolha feita no Windows (Configurações › Barra de tarefas).
- **A barra nativa do Windows não aparece mais** quando o mouse encosta na borda inferior; só o Dock do MacBar.
- **Mídia**: clicar no bloco de mídia da Central de Controle (fora dos botões) traz para a frente o app que está tocando. Nos navegadores, abre a janela com a aba da música ou vídeo.
- A captura dos ícones da bandeja ficou mais robusta, e o menu da setinha tem **Recarregar ícones da bandeja**.

## Novidades da versão 2.1

- **Bordas do Dock limpas**: os cantos arredondados agora são suavizados e totalmente transparentes por fora, sem a "sombra quadrada".
  - O desfoque do Windows ignora formas arredondadas, então ele foi retirado do Dock, dos menus e da Central de Controle, que agora usam fundo translúcido.
  - A barra superior, que é retangular, continua com desfoque.
- **Hover do Dock sem sombreamento**: fica só a ampliação do ícone.
- **Pré-visualização das janelas** ao parar o mouse sobre um app aberto no Dock, mesmo com uma janela só.
  - As miniaturas são ao vivo e desenhadas pelo próprio Windows (DWM), sem custo de CPU para o MacBar.
  - O pop-up fica aberto enquanto o ponteiro estiver sobre o ícone ou sobre ele.
  - Clique numa miniatura para abrir a janela. O **×** (ou o clique do meio) fecha a janela.
  - Janelas minimizadas aparecem com o ícone do app.
- **Mídia de verdade na Central de Controle**: capa do álbum, título, artista, app de origem e estado (tocando/pausado), lidos da sessão de mídia do Windows. Funciona com Spotify, navegadores (YouTube etc.) e outros players. Só é consultada enquanto a Central de Controle está aberta.

## Novidades da versão 2.0

- **Dock inteligente**: some sozinho quando a janela do topo está maximizada e volta quando ela não está. Para chamá-lo nesse estado, encoste o mouse na borda inferior da tela.
- **Menus próprios em estilo macOS** em todo o app: barra, Dock e lado direito. Têm fundo desfocado, destaque azul, interruptores, controles deslizantes, gráficos e calendário. Dá para deslizar o mouse de um menu para outro ou usar ← →.
- **Lado direito autônomo**: nada abre a barra de tarefas nem os painéis do Windows.
  - **Bandeja própria**: os ícones do Discord, Steam, OneDrive etc. aparecem direto na barra, aceitam clique e botão direito, e os que não couberem vão para o menu **»**.
  - **Wi-Fi**: ligar e desligar, lista de redes, conectar (pede a senha quando necessário) e desconectar.
  - **Som**: volume, mudo e troca do dispositivo de saída. A roda do mouse sobre o ícone também ajusta o volume.
  - **Bateria**: carga, tempo restante e modo de energia (eficiência, equilibrado, desempenho).
  - **Relógio**: calendário do mês com navegação.
  - **Busca (lupa ou Alt+Espaço)**: encontra apps, faz contas ("12*3+4") e pesquisa na web.
  - **Bluetooth**: liga e desliga, e lista os dispositivos pareados (pela Central de Controle).
- **Monitor de CPU e RAM** na barra, com mini-gráfico. Ao clicar, abre um menu com gráficos, os processos que mais usam CPU e memória, e o modo de energia.
- **Preferências** reunidas em um menu (logo ▸ Preferências do MacBar…), sem precisar editar arquivo.

## Como usar

1. Rode o `MacBar.exe`.
2. Em **logo ▸ Preferências do MacBar…** você liga "Iniciar com o Windows" e ajusta todo o resto.
3. Para sair, use **Sair do MacBar**, no fim desse mesmo menu. A barra de tarefas do Windows volta ao normal.

> O Windows pode mostrar o aviso do SmartScreen porque o executável não é assinado. Clique em *Mais informações → Executar assim mesmo*, ou compile você mesmo (veja abaixo).

## Comportamento do Dock

O modo é escolhido em Preferências ou com o botão direito no separador do Dock:

| Modo | O que faz |
|---|---|
| Sempre visível | Reserva o espaço na tela; janelas maximizadas param acima do Dock |
| **Ocultar com janela maximizada** (padrão) | Some quando a janela do topo está maximizada e reaparece quando não está. Com o Dock escondido, encoste o mouse na borda de baixo para mostrá-lo |
| Ocultar sempre | Só aparece ao encostar o mouse na borda inferior |

Nos outros monitores, o Dock aparece ao encostar o mouse na borda inferior de cada um (o padrão). Isso pode ser mudado em **Preferências → Vários monitores** ou com o botão direito no separador do Dock de um monitor secundário.

## Consumo de recursos

- Tudo é orientado a eventos: troca de janela, rede, energia, volume e bandeja chegam por notificação do Windows, sem polling.
- Os hooks de mouse e teclado que fazem os menus funcionarem **só existem enquanto um menu está aberto**.
- Quando os menus estão fechados, o trabalho periódico é este:
  - O monitor lê CPU/RAM (2 chamadas do sistema) **a cada 2 s** e redesenha só o trecho dele na barra.
  - O Dock inteligente confere **a cada 0,5 s** se a janela do topo foi maximizada. São poucas chamadas baratas, porque o Windows não avisa quando uma janela é maximizada.
- A lista de processos só é lida com o menu de recursos aberto.
- O Wi-Fi, o Bluetooth e a busca de apps rodam em uma thread de trabalho criada sob demanda, que fica parada quando não há o que fazer.
- O desfoque da barra superior e as miniaturas da pré-visualização são feitos pelo próprio Windows (DWM).
- A mídia em reprodução só é consultada (1×/s) enquanto a Central de Controle está aberta.
- Para o mínimo absoluto, desligue o monitor de recursos ou use o Dock em modo "Sempre visível".

## Configurações

Todas ficam disponíveis no menu de Preferências. O arquivo é `%APPDATA%\MacBar\MacBar.ini`; se editar à mão, use **Recarregar** saindo e abrindo o app.

| Seção | Chave | Padrão | Descrição |
|---|---|---|---|
| Geral | OcultarBarraDeTarefas | 1 | Esconde a barra de tarefas do Windows |
| Geral | Desfoque | 1 | Transparência com desfoque |
| Geral | Tema | 0 | 0 = segue o Windows, 1 = claro, 2 = escuro |
| Geral | AtalhoBusca | 1 | Alt+Espaço abre a busca |
| Geral | ModoEco | 1 | EcoQoS (Windows 11) |
| Barra | MonitorRecursos | 1 | CPU/RAM na barra |
| Barra | IntervaloMonitor | 2 | Segundos entre leituras (1–10) |
| Barra | IconesBandeja | 1 | Ícones da bandeja na barra |
| Barra | MaxIconesBandeja | 10 | O restante vai para o menu » |
| Barra | MostrarSom / MostrarBateria / PorcentagemBateria / MostrarSegundos | 1/1/1/0 | |
| Dock | Modo | 1 | 0 fixo, 1 inteligente, 2 ocultar sempre |
| Dock | TamanhoIcone | 48 | |
| Dock | Ampliacao | 1.6 | 1.0 desliga |
| Dock | CliqueMinimiza | 1 | Clicar no app ativo minimiza |
| Monitores | DockOutrosMonitores | 1 | 0 = só no principal, 1 = aparece ao encostar na borda, 2 = mesmo modo do principal |
| Monitores | EspelharBarra | 0 | Barra superior também nos outros monitores |

Os apps fixados ficam em `[Fixados]` e também podem ser editados pelo botão direito no Dock (**Manter no Dock**). São aceitos caminhos de `.exe`, atalhos `.lnk`, pastas e `shell:AppsFolder\<ID>` (rode `Get-StartApps` no PowerShell para ver os IDs).

## Segurança: a barra de tarefas sempre volta

- Ao sair, desligar, fazer logoff ou em caso de erro, o MacBar restaura a barra de tarefas original.
- Se o processo for morto à força, rode **`Restaurar barra de tarefas.bat`**, rode `MacBar.exe --restore` ou simplesmente abra o MacBar de novo.

## Limitações conhecidas

- A barra e o Dock aparecem só no **monitor principal**.
- Ícones da bandeja:
  - Para recebê-los, o MacBar registra uma janela da área de notificação à frente da do Explorer e repassa tudo a ele. As notificações (toasts) continuam sendo do Windows.
  - Se algum app se comportar mal com isso, desligue **Ícones da bandeja na barra** nas Preferências.
- No Windows 11 24H2+, listar redes Wi-Fi exige a permissão de **Localização** para apps da área de trabalho. O menu de Wi-Fi mostra um atalho para ativá-la.
- Redes Wi-Fi corporativas (802.1X) e o pareamento de novos dispositivos Bluetooth abrem as Configurações do Windows.
- Os menus genéricos (Arquivo, Editar…) enviam atalhos padrão. Apps com menu Win32 clássico mostram o menu real.
- A mídia em reprodução exige Windows 10 1809 ou mais recente, e o app precisa publicar a sessão de mídia no Windows (a maioria publica). No Windows 10, o pop-up de pré-visualização tem cantos arredondados mais simples, sem a sombra do Windows 11.

## Compilar

- **Visual Studio**: abra o *x64 Native Tools Command Prompt* e rode `build.bat`.
- **MSYS2 / MinGW-w64** (ou Linux com `mingw-w64`): rode `make`.

| Arquivo | Conteúdo |
|---|---|
| `main.cpp` | Inicialização, hooks e appbars |
| `menubar.cpp` | Barra superior |
| `dock.cpp` | Dock (incluindo o modo inteligente) |
| `cc.cpp` | Central de Controle |
| `menu.cpp` | Componente de menu estilo macOS |
| `menus.cpp` | Conteúdo de cada menu |
| `tray.cpp` | Host da bandeja |
| `monitor.cpp` | CPU, RAM e processos |
| `net.cpp` | Wi-Fi, rádios e Bluetooth |
| `audio.cpp` | Volume e dispositivos de saída |
| `input.cpp` | Senha do Wi-Fi e Busca |
| `preview.cpp` | Pré-visualização das janelas no Dock |
| `media.cpp` | Mídia em reprodução (capa, título, estado) |
| `system.cpp` | Energia, tema e barra de tarefas |
| `apps.cpp` | Janelas e ícones |
| `render.cpp` | Desenho, tema e configurações |
