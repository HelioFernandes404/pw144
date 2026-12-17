#!/usr/bin/env bash
# Autologin nativo do ElementClient (32-bit, build 2457):
#   elementclient.exe startbypatcher user:LOGIN pwd:SENHA [area:"GRUPO"] [role:"NICK"]
# O cliente preenche login e (com role) seleciona o personagem, mas ainda mostra a lista
# de servidores; é preciso um clique em "Escolher". Depois disso ele entra no mundo sozinho.
#
# uso: autologin-cliente.sh [--conta N | --cliente DIR] [--area "GRUPO"] [--role "NICK"]
#                            [--escolher X,Y] [--sem-area] [--sem-role] [--run DIR]
#
# Credenciais vêm do keyring. ATENÇÃO: a senha aparece na linha de comando do processo do
# cliente enquanto ele roda (limitação do autologin nativo); não grave senha em arquivos.
set -euo pipefail

A="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONTA=1
CLIENTE=""
AREA=""
ROLE=""
ESCOLHER=""
SEM_AREA=0
SEM_ROLE=0
RUN=""
export WINEPREFIX="${WINEPREFIX:-$HOME/.local/share/wineprefixes/theclassicpw}"
EC_NO_MUNDO='DoOvertimeCheck\(bStart=false, iCheckID=1|SetServerTime'
EC_ERRO='OutputLinkSevError|Wrong Data Version'

msg() { printf '>> %s\n' "$*"; }
erro() { printf 'erro: %s\n' "$*" >&2; exit 1; }
segredo() { secret-tool lookup app theclassicpw campo "$1"; }

while [[ $# -gt 0 ]]; do
  case "$1" in
    --conta) CONTA="${2:?}"; shift 2 ;;
    --cliente) CLIENTE="${2:?}"; shift 2 ;;
    --area) AREA="${2:?}"; shift 2 ;;
    --role) ROLE="${2:?}"; shift 2 ;;
    --escolher) ESCOLHER="${2:?}"; shift 2 ;;
    --sem-area) SEM_AREA=1; shift ;;
    --sem-role) SEM_ROLE=1; shift ;;
    --run) RUN="${2:?}"; shift 2 ;;
    -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
    *) erro "argumento desconhecido: $1" ;;
  esac
done

[[ $CONTA =~ ^[0-9]+$ ]] || erro "conta inválida"
[[ -n $CLIENTE ]] || CLIENTE="$A/build/cliente-rota-$CONTA"
[[ -d $CLIENTE ]] || erro "cliente não encontrado: $CLIENTE"
CLIENTE="$(realpath "$CLIENTE")"
[[ -f $CLIENTE/ELEMENTCLIENT.EXE ]] || erro "ELEMENTCLIENT.EXE não encontrado em $CLIENTE"
[[ -n $RUN ]] || RUN="$(mktemp -d /tmp/cliente-autologin-XXXX)"
mkdir -p "$RUN"
EC_LOG="$CLIENTE/logs/EC.log"

# Clique em "Escolher" da lista de servidores: explícito ou do calibracao.env (janela original).
if [[ -z $ESCOLHER && -f $A/live/calibracao.env ]]; then
  # shellcheck disable=SC1090
  ESCOLHER="$(. "$A/live/calibracao.env"; printf '%s' "${PRE_LOGIN%% *}")"
fi
[[ -z $ROLE ]] && SEM_ROLE=1

if ! usuario="$(segredo usuario 2>/dev/null)" || [[ -z $usuario ]] \
   || ! senha="$(segredo senha 2>/dev/null)" || [[ -z $senha ]]; then
  erro "credenciais ausentes no keyring (app theclassicpw campo usuario|senha)"
fi
limpar() { usuario=""; senha=""; }
trap limpar EXIT

if pgrep -x ELEMENTCLIENT.E >/dev/null 2>&1; then
  erro "já existe cliente aberto; feche antes de abrir outro"
fi

if [[ -f $EC_LOG ]]; then mv "$EC_LOG" "$RUN/EC.anterior.log"; fi

msg "abrindo $CLIENTE em $RUN"
cd "$CLIENTE"
args=(ELEMENTCLIENT.EXE startbypatcher "user:$usuario" "pwd:$senha")
if [[ $SEM_AREA -eq 0 && -n $AREA ]]; then args+=("area:$AREA"); fi
if [[ $SEM_ROLE -eq 0 && -n $ROLE ]]; then args+=("role:$ROLE"); fi
setsid wine "${args[@]}" >"$RUN/wine.out" 2>&1 </dev/null &
unset usuario senha

janela() {
  local w melhor="" area=0 WIDTH HEIGHT
  for w in $(xdotool search --onlyvisible --class elementclient 2>/dev/null); do
    eval "$(xdotool getwindowgeometry --shell "$w")"
    if ((WIDTH * HEIGHT > area)); then area=$((WIDTH * HEIGHT)); melhor=$w; fi
  done
  [[ -n $melhor ]] && echo "$melhor"
}

for i in $(seq 120); do
  if WID="$(janela)"; then msg "janela criada (${WID})"; break; fi
  [[ $i -eq 120 ]] && erro "a janela não apareceu em 120 s"
  sleep 1
done

if [[ -n $ESCOLHER ]]; then
  # A lista de servidores leva alguns segundos para montar; clicar cedo demais não aciona.
  sleep 6
  msg "clicando em Escolher (${ESCOLHER})"
  xdotool mousemove --window "$WID" "${ESCOLHER%,*}" "${ESCOLHER#*,}" sleep 0.3 click 1
fi

for i in $(seq 120); do
  if [[ -f $EC_LOG ]] && tr -d '\r' <"$EC_LOG" | grep -qaE "$EC_ERRO"; then
    erro "servidor recusou (veja $EC_LOG)"
  fi
  if [[ -f $EC_LOG ]] && tr -d '\r' <"$EC_LOG" | grep -qaE "$EC_NO_MUNDO"; then
    msg "login concluído; personagem no mundo (EC.log)"
    echo "$RUN"
    exit 0
  fi
  sleep 1
done
erro "tempo esgotado aguardando entrar no mundo; veja $EC_LOG"
