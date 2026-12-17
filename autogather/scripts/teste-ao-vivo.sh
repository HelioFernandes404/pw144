#!/usr/bin/env bash
# Teste ao vivo da policy de teste (patch-teste-h1) no cliente.
#
# uso: teste-ao-vivo.sh fumaca                    abre o jogo, ajusta a janela, confere captura e mouse, fecha (sem login)
#      teste-ao-vivo.sh credenciais               grava usuario e senha no GNOME Keyring (voce digita; nada vai para arquivo)
#      teste-ao-vivo.sh calibrar                  abre o jogo e grava os pontos de login, personagem e Auto-Cultivo
#      teste-ao-vivo.sh rodar [--auto] [--manter] ciclo completo; --auto roda sem perguntas e sem o modo coletar;
#                                                 --manter deixa o PCK de teste instalado no fim
#
# Ciclo: testes offline -> gera e instala o PCK -> abre o jogo -> login -> personagem -> mundo ->
#        andar + varredura (nao coleta) -> capturas e logs -> fecha o jogo -> restaura o PCK.
# O personagem entra onde saiu da ultima vez: deixe-o perto de recursos de coleta.
# O script nunca inicia o modo coletar sozinho e nunca mexe no desafio anti-bot.
# A senha vai do keyring direto para o xdotool por stdin: nao aparece em arquivo, log ou linha de comando.
# Resultados (capturas, logs) ficam em autogather/runs/<data>-<tipo>/.
set -euo pipefail

A="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
G="$(realpath "$A/../The Classic PW 1.4.4")"
PATCH="$A/patch-teste-h1"
PCK_TESTE="$A/build/configs.pck.teste-h1"
CAL="$A/live/calibracao.env"
LOG_TESTE="$G/userdata/autogather_teste.log"
EC_LOG="$G/logs/EC.log"
CLASSE='elementclient'
HL_JANELA='window = "class:^(elementclient.exe)$"' # seletor para os dispatchers Lua do Hyprland 0.56
LARGURA="${LARGURA:-1280}" ALTURA="${ALTURA:-800}" # tamanho fixo da janela (pixels logicos do Hyprland)
export WINEPREFIX="${WINEPREFIX:-$HOME/.local/share/wineprefixes/theclassicpw}"

# Marcas do EC.log observadas numa sessao (14:38-15:03 de 16/12): login pronto, login aceito, mundo carregado.
EC_TELA_LOGIN='TC144 login video: intro ended'
EC_LOGIN_OK='DoOvertimeCheck\(bStart=false, iCheckID=0'
EC_NO_MUNDO='DoOvertimeCheck\(bStart=false, iCheckID=1|SetServerTime'
EC_ERRO_LINK='OutputLinkSevError|Wrong Data Version'

INSTALADO=0 MANTER=0 AUTO=0 ABERTO=0 COLETADO=1 RUN="" INI=""

msg() { printf '\n>> %s\n' "$*"; }
erro() { printf 'erro: %s\n' "$*" >&2; exit 1; }
precisa() { local t; for t in "$@"; do command -v "$t" >/dev/null || erro "falta o comando $t"; done; }
jogo_aberto() { pgrep -fi 'elementclient\.exe' >/dev/null; }
novo_run() { local d; d="$A/runs/$(date +%Y%m%d-%H%M%S)-$1"; mkdir -p "$d"; echo "$d"; }
segredo() { secret-tool lookup app theclassicpw campo "$1"; }
tem_credenciais() { segredo usuario >/dev/null 2>&1 && segredo senha >/dev/null 2>&1; }

# Id X11 da maior janela visivel do cliente.
janela() {
  local w melhor="" area=0 WINDOW X Y WIDTH HEIGHT SCREEN
  for w in $(xdotool search --onlyvisible --class "$CLASSE" 2>/dev/null); do
    eval "$(xdotool getwindowgeometry --shell "$w")"
    if ((WIDTH * HEIGHT > area)); then area=$((WIDTH * HEIGHT)); melhor=$w; fi
  done
  [[ -n $melhor ]] || return 1
  echo "$melhor"
}

# Posicao e tamanho da janela no espaco X11 (o mesmo do xdotool): JX JY JW JH.
geometria() {
  # shellcheck disable=SC2034 # WINDOW e SCREEN vem do eval do xdotool
  local w WINDOW X Y WIDTH HEIGHT SCREEN
  w="$(janela)" || erro "janela do jogo nao encontrada"
  eval "$(xdotool getwindowgeometry --shell "$w")"
  JX=$X JY=$Y JW=$WIDTH JH=$HEIGHT
}

hl() { hyprctl dispatch "hl.dsp.$1" >/dev/null; }
focar() { hl "focus({ $HL_JANELA })"; sleep 0.5; }

# Janela flutuante, tamanho fixo e centralizada: os pontos calibrados dependem disso.
fixar_janela() {
  focar
  hl "window.float({ action = \"on\", $HL_JANELA })"
  hl "window.resize({ x = $LARGURA, y = $ALTURA, $HL_JANELA })"
  hl "window.center({ $HL_JANELA })"
  sleep 2
}

# "x y largura altura" da janela em pixels logicos do Hyprland.
cliente_hypr() {
  hyprctl clients -j | jq -r --arg c "$CLASSE" '
    [.[] | select((.class | test($c; "i")) and .mapped and (.hidden | not))]
    | max_by(.size[0] * .size[1]) // empty
    | "\(.at[0]) \(.at[1]) \(.size[0]) \(.size[1])"'
}

# Captura a regiao da janela do jogo; foca o jogo antes para nao capturar o que estiver por cima.
captura() {
  local ax ay sw sh
  if [[ $(hyprctl activewindow -j | jq -r '.class // ""') != elementclient.exe ]]; then focar; fi
  read -r ax ay sw sh < <(cliente_hypr) || true
  if [[ -z ${sh:-} ]]; then echo "  (sem janela para capturar: $1)"; return 0; fi
  grim -c -g "$ax,$ay ${sw}x$sh" "$RUN/$1.png"
  echo "  captura: $1.png"
}

clicar() {
  local w
  w="$(janela)" || erro "janela do jogo sumiu"
  xdotool mousemove --window "$w" "${1%,*}" "${1#*,}" sleep 0.2 click 1
}

# Passo calibrado: "x,y" clica; "tecla:<combinacao do xdotool>" aperta a tecla (ex.: tecla:ctrl+F12).
acionar() {
  if [[ $1 == tecla:* ]]; then xdotool key --clearmodifiers "${1#tecla:}"; else clicar "$1"; fi
}

# Clica no campo, apaga o conteudo e digita o segredo vindo do keyring por stdin.
preencher() {
  clicar "$1"
  sleep 0.3
  xdotool key --clearmodifiers End
  xdotool key --clearmodifiers --repeat 40 --delay 15 BackSpace
  segredo "$2" | tr -d '\n' | xdotool type --clearmodifiers --delay 60 --file -
}

# Posicao do cursor relativa a janela, no espaco X11 do xdotool ("x,y"). O cursor vem do Hyprland
# (pixels logicos) porque o xdotool getmouselocation nao acompanha o cursor real no XWayland.
posicao_relativa() {
  local c cx cy ax ay sw sh
  geometria
  read -r ax ay sw sh < <(cliente_hypr) || true
  [[ -n ${sh:-} ]] || erro "janela do jogo nao encontrada no Hyprland"
  c="$(hyprctl cursorpos)"
  cx=${c%%,*} cy=${c##*, }
  ((cx >= ax && cx < ax + sw && cy >= ay && cy < ay + sh)) || erro "o mouse nao estava sobre a janela do jogo"
  echo "$(((cx - ax) * JW / sw)),$(((cy - ay) * JH / sh))"
}

# marcar "<descricao>" ["<alternativa>"]: Enter e 5 s com o mouse parado sobre o ponto.
# Com alternativa, digitar qualquer coisa antes do Enter devolve vazio (pular ou terminar).
marcar() {
  local r i
  read -rp "  $1: Enter e deixe o mouse parado sobre ele${2:+ (ou digite algo + Enter: $2)}: " r
  if [[ -n ${2:-} && -n $r ]]; then echo ""; return 0; fi
  for i in 5 4 3 2 1; do printf '%s ' "$i" >&2; sleep 1; done
  echo >&2
  posicao_relativa
}

# esperar_ec <regex> <segundos> [regex de erro]: 0 achou, 1 tempo esgotado, 2 achou o erro.
esperar_ec() {
  local i
  for ((i = 0; i < $2; i++)); do
    if [[ -f $EC_LOG ]]; then
      if [[ -n ${3:-} ]] && tr -d '\r' <"$EC_LOG" | grep -qE "$3"; then return 2; fi
      if tr -d '\r' <"$EC_LOG" | grep -qE "$1"; then return 0; fi
    fi
    sleep 1
  done
  return 1
}

# etapa_ec <nome> <regex> <segundos>: espera a marca ou aborta com captura.
etapa_ec() {
  local rc=0
  esperar_ec "$2" "$3" "$EC_ERRO_LINK" || rc=$?
  case $rc in
    0) return 0 ;;
    2) captura "$1-erro"; erro "$1: o servidor recusou ($(tr -d '\r' <"$EC_LOG" | grep -E "$EC_ERRO_LINK" | tail -1))" ;;
    *) captura "$1-tempo"; erro "$1: nada no EC.log apos $3 s" ;;
  esac
}

abrir_jogo() {
  local i
  if [[ -f $EC_LOG ]]; then mv "$EC_LOG" "$RUN/EC.anterior.log"; fi
  COLETADO=0 ABERTO=1
  setsid "$HOME/.local/bin/theclassicpw" >"$RUN/wine.out" 2>&1 </dev/null &
  for i in $(seq 120); do
    if janela >/dev/null; then fixar_janela; return 0; fi
    sleep 1
  done
  erro "a janela do jogo nao apareceu em 120 s"
}

fechar_jogo() {
  local i
  wineserver -k 2>/dev/null || true
  for i in $(seq 30); do
    if ! jogo_aberto; then return 0; fi
    sleep 1
  done
  echo "aviso: o jogo ainda parece aberto" >&2
}

coletar_resultados() {
  COLETADO=1
  if [[ -f $LOG_TESTE ]]; then mv "$LOG_TESTE" "$RUN/autogather_teste.log"; fi
  if [[ -f $EC_LOG ]]; then
    tr -d '\r' <"$EC_LOG" | grep -v '^$' >"$RUN/EC.log"
    grep -aiE 'autopolicy|lua|AFilePack|AFileImage|pck|OutputLinkSevError' "$RUN/EC.log" >"$RUN/EC.relevante.log" || true
  fi
  cp "$G"/userdata/autopolicy/*.ini "$RUN/" 2>/dev/null || true
  echo "resultados em $RUN"
}

encerrar() {
  local rc=$?
  trap - EXIT
  if ((ABERTO)) && jogo_aberto; then fechar_jogo; fi
  if ((!COLETADO)); then coletar_resultados; fi
  if [[ -n $INI ]]; then cp -p "$RUN/autopolicy.original.ini" "$INI"; fi
  if ((INSTALADO)); then
    if ((MANTER)); then echo "PCK de teste mantido instalado (restaurar: scripts/restaurar-configs.sh)"
    else "$A/scripts/restaurar-configs.sh"; fi
  fi
  exit "$rc"
}

conta_fim() { local n; n=$(grep -c 'fim:' "$LOG_TESTE" 2>/dev/null) || true; echo "${n:-0}"; }

# Espera uma nova linha "fim:" no log do teste, capturando a tela a cada 5 s (ate 3 min).
esperar_fim() {
  local antes i=0 limite=36
  antes=$(conta_fim)
  while ((i < limite)); do
    sleep 5
    i=$((i + 1))
    captura "$1-$(printf %02d "$i")"
    if (($(conta_fim) > antes)); then
      echo "  $(grep 'fim:' "$LOG_TESTE" | tail -1)"
      return 0
    fi
    if ((i == 3)) && [[ ! -f $LOG_TESTE ]]; then
      echo "  sem log do teste apos 15 s (biblioteca io fechada?): so capturas por mais 1 min"
      limite=15
    fi
  done
  echo "  sem 'fim:' no log apos $((i * 5)) s"
}

# Ajusta o .ini do Auto-Cultivo do personagem antes de abrir o jogo (o original volta no fim):
# autopick=1, porque o SearchTarget so devolve matter com "Coletar:" diferente de Nenhuma, e
# Duracao diferente de 1 minuto, que e o sinal do modo coletar na policy de teste.
preparar_config() {
  local inis=("$G"/userdata/autopolicy/*.ini)
  [[ ${#inis[@]} -eq 1 && -f ${inis[0]} ]] || erro "esperava um unico .ini em userdata/autopolicy (achei ${#inis[@]})"
  cp -p "${inis[0]}" "$RUN/autopolicy.original.ini"
  INI="${inis[0]}"
  sed -i -E 's/^(autopick[[:space:]]*=[[:space:]]*)[0-9]+/\11/; s/^(keeping_time[[:space:]]*=[[:space:]]*)60000\b/\13600000/' "$INI"
}

carregar_calibracao() {
  [[ -f $CAL ]] || erro "sem calibracao: rode '$0 calibrar'"
  # shellcheck source=/dev/null
  source "$CAL"
  geometria
  [[ ${JW}x${JH} == "$JANELA" ]] || erro "a janela esta em ${JW}x${JH}, calibrada em $JANELA: rode '$0 calibrar'"
}

login() {
  local p
  etapa_ec login-tela "$EC_TELA_LOGIN" 120
  sleep 3
  captura 01-login
  focar
  for p in $PRE_LOGIN; do clicar "$p"; sleep 1.5; done
  preencher "$LOGIN_USUARIO" usuario
  preencher "$LOGIN_SENHA" senha
  clicar "$LOGIN_ENTRAR"
  etapa_ec login "$EC_LOGIN_OK" 60
}

entrar_no_mundo() {
  local p
  sleep 4
  captura 02-personagens
  focar
  for p in $ANTES_ENTRAR; do clicar "$p"; sleep 1.5; done
  clicar "$ENTRAR_JOGO"
  etapa_ec entrar "$EC_NO_MUNDO" 120
  sleep 10
  captura 03-no-mundo
}

fumaca() {
  local w
  precisa xdotool hyprctl jq grim wineserver
  if jogo_aberto; then erro "feche o jogo antes da fumaca"; fi
  RUN="$(novo_run fumaca)"
  msg "abrindo o jogo (sem login)"
  abrir_jogo
  w="$(janela)"
  geometria
  echo "  janela X11 $w em ${JX},${JY} ${JW}x${JH}"
  echo "  Hyprland: $(hyprctl clients -j | jq -c '[.[] | select(.class | test("elementclient"; "i")) | {class, floating, at, size}]')"
  if esperar_ec "$EC_TELA_LOGIN" 120; then echo "  EC.log: tela de login pronta"; else echo "  EC.log: sem a marca da tela de login"; fi
  sleep 3
  captura 01-login
  focar
  xdotool mousemove --window "$w" $((JW / 2)) $((JH / 2))
  sleep 0.5
  captura 02-mouse-centro
  echo "  o cursor do jogo deve aparecer no centro de 02-mouse-centro.png"
  msg "fechando"
  fechar_jogo
  coletar_resultados
}

credenciais() {
  precisa secret-tool
  echo "O secret-tool pede cada valor no terminal; nada e gravado em arquivo."
  secret-tool store --label='The Classic PW (usuario)' app theclassicpw campo usuario
  secret-tool store --label='The Classic PW (senha)' app theclassicpw campo senha
  tem_credenciais && echo "credenciais gravadas no keyring"
}

calibrar() {
  local pre=() antes=() abrir=() p r LOGIN_USUARIO LOGIN_SENHA LOGIN_ENTRAR ENTRAR_JOGO INICIAR SAIR
  precisa xdotool hyprctl jq grim wineserver
  if jogo_aberto; then erro "feche o jogo: a calibracao abre o jogo e comeca na tela de login"; fi
  RUN="$(novo_run calibracao)"
  abrir_jogo
  etapa_ec login-tela "$EC_TELA_LOGIN" 120
  echo "Para cada ponto: Enter aqui, depois deixe o mouse parado sobre o ponto no jogo ate a contagem acabar."

  msg "tela inicial"
  while p="$(marcar 'proximo clique antes do login (ex.: Escolher, no dialogo de servidores)' 'o formulario de login ja esta visivel')" && [[ -n $p ]]; do
    pre+=("$p")
    focar
    clicar "$p"
    sleep 1.5
    captura "cal-pre-${#pre[@]}"
  done
  LOGIN_USUARIO="$(marcar 'campo de usuario')"
  LOGIN_SENHA="$(marcar 'campo de senha')"
  LOGIN_ENTRAR="$(marcar 'botao de entrar')"
  if tem_credenciais; then
    echo "  testando o login automatico com esses pontos"
    focar
    preencher "$LOGIN_USUARIO" usuario
    preencher "$LOGIN_SENHA" senha
    clicar "$LOGIN_ENTRAR"
  else
    echo "  sem credenciais no keyring ('$0 credenciais'): faca o login voce mesmo agora"
  fi
  etapa_ec login "$EC_LOGIN_OK" 300

  msg "selecao de personagem"
  sleep 4
  while p="$(marcar 'proximo clique antes de Entrar (ex.: Ok do aviso, personagem na lista)' 'so falta o Entrar')" && [[ -n $p ]]; do
    antes+=("$p")
    focar
    clicar "$p"
    sleep 1.5
    captura "cal-antes-entrar-${#antes[@]}"
  done
  ENTRAR_JOGO="$(marcar 'botao Entrar')"
  focar
  clicar "$ENTRAR_JOGO"
  etapa_ec entrar "$EC_NO_MUNDO" 120
  sleep 10
  captura cal-no-mundo

  msg "Auto-Cultivo (janela fechada)"
  while p="$(marcar 'proximo clique que abre o Auto-Cultivo' 'a janela ja abriu')" && [[ -n $p ]]; do
    abrir+=("$p")
    focar
    clicar "$p"
    sleep 1.5
    captura "cal-abrir-${#abrir[@]}"
  done
  ((${#abrir[@]})) || erro "nenhum clique de abertura gravado"
  read -rp "  A janela Auto-Cultivo abriu com os cliques do script? [s/N] " r
  [[ $r == [sS] ]] || erro "os cliques do xdotool nao abriram a janela; calibracao descartada"
  INICIAR="$(marcar 'botao Iniciar (o script NAO clica)')"
  SAIR="$(marcar 'botao Sair')"
  focar
  clicar "$SAIR"
  sleep 1.5
  captura cal-sair
  read -rp "  A janela Auto-Cultivo fechou com o clique do script? [s/N] " r
  [[ $r == [sS] ]] || erro "o clique em Sair nao fechou a janela; calibracao descartada"

  geometria
  mkdir -p "$(dirname "$CAL")"
  {
    printf 'JANELA=%sx%s\nPRE_LOGIN="%s"\n' "$JW" "$JH" "${pre[*]}"
    printf 'LOGIN_USUARIO=%s\nLOGIN_SENHA=%s\nLOGIN_ENTRAR=%s\n' "$LOGIN_USUARIO" "$LOGIN_SENHA" "$LOGIN_ENTRAR"
    printf 'ANTES_ENTRAR="%s"\nENTRAR_JOGO=%s\n' "${antes[*]}" "$ENTRAR_JOGO"
    printf 'ABRIR="%s"\nINICIAR=%s\nSAIR=%s\n' "${abrir[*]}" "$INICIAR" "$SAIR"
  } >"$CAL"
  echo "calibracao gravada em $CAL"
  fechar_jogo
  coletar_resultados
}

rodar() {
  local p r JANELA PRE_LOGIN LOGIN_USUARIO LOGIN_SENHA LOGIN_ENTRAR ANTES_ENTRAR ENTRAR_JOGO ABRIR INICIAR SAIR
  precisa node lua5.1 luac5.1 xdotool hyprctl jq grim wineserver md5sum secret-tool
  if jogo_aberto; then erro "feche o jogo antes de rodar o teste"; fi
  [[ -f $CAL ]] || erro "sem calibracao: rode '$0 calibrar'"
  # shellcheck source=/dev/null
  (source "$CAL" && [[ -n ${ABRIR:-} && -n ${INICIAR:-} ]]) || erro "calibracao sem os cliques do Auto-Cultivo: rode '$0 calibrar'"
  if ((AUTO)) && ! tem_credenciais; then erro "--auto precisa das credenciais no keyring: rode '$0 credenciais'"; fi
  RUN="$(novo_run teste)"

  msg "1/7 testes offline"
  "$A/scripts/testar-offline.sh" | tee "$RUN/offline.txt"

  msg "2/7 gerando e instalando o PCK de teste"
  "$A/scripts/gerar-pck.sh" "$PATCH" "$PCK_TESTE"
  INSTALADO=1
  cp "$PCK_TESTE" "$G/configs.pck"
  cmp "$PCK_TESTE" "$G/configs.pck"
  rm -f "$LOG_TESTE"
  preparar_config

  msg "3/7 abrindo o jogo e entrando no mundo"
  abrir_jogo
  carregar_calibracao
  if tem_credenciais; then
    login
  else
    echo "sem credenciais no keyring: faca o login voce mesmo"
    etapa_ec login "$EC_LOGIN_OK" 300
  fi
  entrar_no_mundo
  if ((!AUTO)); then
    read -rp "Personagem perto dos recursos, sem monstros e sem itens no chao? Enter para continuar: " r
  fi
  carregar_calibracao

  msg "4/7 iniciando andar + varredura"
  focar
  for p in $ABRIR; do acionar "$p"; sleep 1.5; done
  captura 04-autocultivo
  clicar "$INICIAR"
  sleep 1
  captura 05-iniciado
  esperar_fim 06-execucao

  msg "5/7 modo coletar (so com voce presente)"
  if ((AUTO)); then
    echo "pulado (--auto)"
  else
    echo "Na janela Auto-Cultivo (Ctrl+F12): Duracao = 1 minuto, Salvar e Abrir Tudo, voce mesmo."
    echo "Se o desafio anti-bot aparecer, responda voce."
    read -rp "Vai rodar o modo coletar agora? [s/N] " r
    if [[ $r == [sS] ]]; then esperar_fim 07-coleta; fi
  fi

  msg "6/7 fechando o jogo"
  fechar_jogo
  coletar_resultados

  msg "7/7 resumo"
  if [[ -f $RUN/autogather_teste.log ]]; then
    grep -E 'etapa|etapas=|fim:| erro:|nao existe' "$RUN/autogather_teste.log" || true
  else
    echo "sem autogather_teste.log"
  fi
}

# Com `source`, so define as funcoes (diagnostico manual).
[[ ${BASH_SOURCE[0]} == "$0" ]] || return 0

trap encerrar EXIT
case "${1:-}" in
  fumaca) fumaca ;;
  credenciais) credenciais ;;
  calibrar) calibrar ;;
  rodar)
    shift
    for p in "$@"; do
      case $p in
        --auto) AUTO=1 ;;
        --manter) MANTER=1 ;;
        *) erro "opcao desconhecida: $p" ;;
      esac
    done
    rodar
    ;;
  *)
    sed -n '3,16p' "$0"
    exit 2
    ;;
esac
