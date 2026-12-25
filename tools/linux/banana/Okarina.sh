# BananaOS runs this shelf entry with bash. package.sh embeds the display in
# this header so an incomplete archive can still explain how to recover.
O=${OKARINA_DIR:-/data/okarina}
CONF=${OKARINA_CONF:-/data/banana/systems.conf}
VERSION='@VERSION@'
SUM=@SUM@
SKIP=@SKIP@
FILES="@FILES@"
case "$SKIP" in
  '' | *[!0-9]*) echo "Okarina.sh: this is the template; tools/linux/package.sh makes the file"; exit 2 ;;
esac
self=$0
shelf=$(cd "$(dirname "$self")" && pwd) || exit 1
part=$O/.okarina-part
tmp=$(mktemp -d /tmp/okarina.XXXXXXXX) || exit 1
trap 'rm -rf "$tmp"' EXIT
log() {
  echo "Okarina.sh: $*" >&2
  if [[ -d $O/logs ]]; then
    echo "$(date '+%Y-%m-%d %H:%M:%S') Okarina.sh $VERSION: $*" >>"$O/logs/install.log"
  fi
}
ui=$tmp/display
printf %s '@DISPLAY@' | base64 -d | gzip -dc >"$ui"
if [[ $(sha256sum "$ui" | cut -d ' ' -f 1) != @DISPLAY_SUM@ ]] || ! chmod 700 "$ui"; then
  log "damaged display, copy Okarina.sh again"
  if [[ -x $O/okarina-linux ]]; then
    "$O/okarina-linux" --message "Copy Okarina.sh to roms/3ds again."
  fi
  exit 1
fi
ui=${OKARINA_UI:-$ui}
# BananaOS has no LANG. X cycles the launcher language independently of the game.
lang=$(cat "$O/launcher-language" 2>/dev/null)
case $lang in [0-4]) ;; *) lang=0 ;; esac
words() { local values=("$@"); printf %s "${values[lang]}"; }
labels() {
  back=$(words Back Zurueck Retour Volver Indietro)
  play=$(words Play Spielen Jouer Jugar Gioca)
  remove=$(words Uninstall Deinstallieren Desinstaller Desinstalar Disinstalla)
  wait_hint=$(words 'Keep the device on' 'Geraet anlassen' 'Ne pas eteindre' 'No apagues la consola' 'Non spegnere')
  game_hint=$(words 'Use a decrypted .cci or .3ds in roms/3ds.' 'Entschluesselte .cci oder .3ds nach roms/3ds kopieren.' 'Copiez un .cci ou .3ds dechiffre dans roms/3ds.' 'Copia un .cci o .3ds descifrado en roms/3ds.' 'Copia un .cci o .3ds decifrato in roms/3ds.')
  space=$(words 'Free space on the card and retry.' 'Speicher freigeben und neu starten.' 'Liberez de la place et reessayez.' 'Libera espacio y vuelve a intentar.' 'Libera spazio e riprova.')
  damaged=$(words 'Copy Okarina.sh to roms/3ds again.' 'Okarina.sh erneut nach roms/3ds kopieren.' 'Recopiez Okarina.sh dans roms/3ds.' 'Copia Okarina.sh de nuevo en roms/3ds.' 'Ricopia Okarina.sh in roms/3ds.')
  saved=$(words 'Your saves stay in' 'Spielstaende bleiben in' 'Sauvegardes conservees dans' 'Partidas guardadas en' 'Salvataggi conservati in')
}
labels
ask() {
  key=$("$ui" "$1" "OKARINA   /   RG DS Plus

$2" "$3" "${4:-wait}") || { log "display unavailable"; exit 1; }
}
fail() {
  log "$1"
  if [[ $mode != --install-only ]]; then ask a "$1" "A  $back"; fi
  exit 1
}
mode=${1:-}
mkdir -p "$O/logs" || fail "$space"
complete() {
  [[ $(cat "$O/VERSION" 2>/dev/null) == "$VERSION" ]] || return 1
  for f in $FILES; do [[ -f $O/$f ]] || return 1; done
}
payload() { tail -c +$((SKIP + 1)) "$self"; }
unpack() {
  if [[ $(payload | sha256sum | cut -d ' ' -f 1) != "$SUM" ]]; then
    log "damaged archive"
    return 2
  fi
  mkdir -p "$part" && payload | tar -xzf - -C "$part" || return 1
  for f in $FILES VERSION; do [[ -f $part/$f ]] || return 2; done
  [[ $(cat "$part/VERSION") == "$VERSION" ]] || { log "version does not match"; return 2; }
}
publish() {
  # VERSION last. An interrupted update must never launch a mixed set.
  sync
  rm -f "$O/VERSION" "$O/pick.sh" && sync || return 1
  if [[ -d $part/vulkan ]]; then mkdir -p "$O/vulkan" || return 1; fi
  for f in $FILES; do
    [[ $f == pick.sh ]] && continue
    mv -f "$part/$f" "$O/$f" || return 1
  done
  sync
  mv -f "$part/pick.sh" "$O/pick.sh" && sync && mv -f "$part/VERSION" "$O/VERSION" && sync || return 1
  rm -rf "$part"
  rm -f "$O/Install Okarina.sh" "$O/Uninstall Okarina.sh"
  log "installed"
}
uninstall() {
  ask a,b "$remove Okarina?

$saved
$O" "A  $remove
B  $back"
  [[ $key == a ]] || exit 0
  # Restore only recorded changes from releases that registered a pick hook.
  if [[ -f $CONF.okarina-state ]]; then
    sh "$root/install.sh" --uninstall "$CONF" >>"$O/logs/install.log" 2>&1 ||
      fail "$remove: $CONF"
  fi
  for f in $FILES VERSION launcher-language launcher-game; do
    rm -f "$O/$f" || fail "$remove: $f"
  done
  rmdir "$O/vulkan" 2>/dev/null || true
  log "uninstalled"
  ask a "$(words Uninstalled Deinstalliert Desinstalle Desinstalado Disinstallato)

$saved
$O" "A  $back"
  exit 0
}
# Put the display at the end of the pipe so the next KMS user waits for
# both the operation and the display to finish.
stage() {
  if [[ $mode == --install-only ]]; then cat >/dev/null
  else "$ui" progress "$1" "$wait_hint"; fi
}
root=$O
fresh=0
rm -rf "$part" || fail "$space"
if ! complete; then
  fresh=1
  root=$part
  # ASSUMPTION: 192 MiB covers allocation overhead, ELF and cold caches.
  # Revisit if a cold start exceeds it (Plus, 2026-12-25: 5 MiB ELF,
  # 118 MiB Mesa cache and 10 MiB vulkan.bin on the installed card).
  need=$((@MIB@ + 192))
  free=$(df -Pk "$O" | awk 'END {print $4}')
  [[ $free =~ ^[0-9]+$ ]] || fail "df: $O"
  free=$((free / 1024))
  (( free >= need )) || fail "$space

$(words Required Benoetigt Requis Necesario Richiesti)  $need MiB
$(words Available Verfuegbar Disponible Disponible Disponibili)  $free MiB"
  unpack | stage "1/3   $(words 'Checking Okarina.sh' 'Pruefe Okarina.sh' 'Verification de Okarina.sh' 'Verificando Okarina.sh' 'Verifica Okarina.sh')"
  result=("${PIPESTATUS[@]}")
  if (( result[0] || result[1] )); then
    rm -rf "$part"
    (( result[0] == 2 )) && fail "$damaged"
    fail "$space"
  fi
  trap 'rm -rf "$tmp" "$part"' EXIT
fi
# Developer deployments install the package without opening either panel.
if [[ $mode == --install-only ]]; then
  if (( fresh )); then publish || fail "$space"; fi
  exit 0
fi
# A request from play.sh already names the dump. It cannot supply shell code.
if [[ -f $O/launch-once ]]; then
  IFS= read -r requested <"$O/launch-once"
  rm -f "$O/launch-once"
  [[ -f $requested && -f $O/VERSION && $fresh == 0 ]] || fail "$game_hint"
  rm -rf "$tmp"
  exec sh "$O/run.sh" "$requested"
fi
# Identify by header before offering Play. The full import still has to
# succeed before publishing the installation. Keep paths as array elements.
games=()
regions=()
selected=0
previous=$(cat "$O/launcher-game" 2>/dev/null)
# Translate the actionable part. The complete diagnostic stays in the log.
issue() {
  case $1 in
    "not Ocarina"*) words 'This is not Ocarina of Time 3D.' 'Das ist nicht Ocarina of Time 3D.' 'Ce jeu est different.' 'El juego es otro.' 'Il gioco e diverso.' ;;
    "an encrypted"*) words 'Encrypted game file.' 'Datei ist verschluesselt.' 'Fichier chiffre.' 'Archivo cifrado.' 'File cifrato.' ;;
    "a version"*) words 'Unsupported revision.' 'Unbekannte Spielversion.' 'Version incompatible.' 'Version incompatible.' 'Versione non supportata.' ;;
    "the dump is damaged"*|"the file is cut short"*) words 'Damaged or incomplete file.' 'Datei defekt oder unvollstaendig.' 'Fichier incomplet ou endommage.' 'Archivo incompleto o danado.' 'File incompleto o danneggiato.' ;;
    "the import could not be written"*) echo "$space" ;;
    *) printf '%s' "$1" ;;
  esac
}
reason=
invalid=
shopt -s nullglob
for path in "$shelf"/*.[cC][cC][iI] "$shelf"/*.3[dD][sS]; do
  [[ -f $path ]] || continue
  if id=$("$root/okarina-import" id "$path" 2>"$tmp/error"); then
    [[ ${path##*/} == "$previous" ]] && selected=${#games[@]}
    games+=("$path")
    regions+=("${id##* }")
  else
    detail=$(cat "$tmp/error")
    log "$detail"
    invalid=${path##*/}
    reason=${detail#"okarina: $path: "}
  fi
done
if [[ -z $invalid ]]; then
  for path in "$shelf"/*.[cC][iI][aA] "$shelf"/*.[cC][xX][iI]; do
    [[ -f $path ]] && invalid=${path##*/}
  done
fi
count=${#games[@]}
auto=wait
if (( !fresh && count )) && [[ ${games[selected]##*/} == "$previous" ]]; then auto=auto; fi
while true; do
  keys=b,x
  bottom="X  $(words Language Sprache Langue Idioma Lingua)
B  $back"
  if [[ -f $O/VERSION ]]; then
    keys+=,y
    bottom="$bottom
Y  $remove"
  fi
  if (( count )); then
    rom=${games[selected]}
    title="Ocarina of Time 3D  /  ${regions[selected]}

${rom##*/}"
    action=$play
    if (( fresh )); then
      action=$(words 'Install & Play' 'Installieren + Spielen' 'Installer et jouer' 'Instalar y jugar' 'Installa e gioca')
      title="$title

$(words 'The first start can take several minutes.' 'Der erste Start kann mehrere Minuten dauern.' 'Le premier lancement peut prendre plusieurs minutes.' 'El primer inicio puede tardar varios minutos.' 'Il primo avvio puo durare alcuni minuti.')"
      old=$(cat "$O/VERSION" 2>/dev/null)
      if [[ $old && $old != "$VERSION" ]]; then
        title="$title

$(words 'Replace version' 'Version ersetzen' 'Remplacer la version' 'Cambiar version' 'Sostituisci versione')
${old%% *} -> ${VERSION%% *}"
      fi
    fi
    if (( count > 1 )); then
      keys+=,l,r
      bottom="L/R  $(words Game Spiel Jeu Juego Gioco)  $((selected+1))/$count
$bottom"
    fi
    keys+=,a
    bottom="A  $action
$bottom"
    if [[ $auto == auto ]]; then
      keys+=,select
      bottom="$bottom
SELECT  $(words Options Optionen Options Opciones Opzioni)"
      title="$title

$(words 'Starting automatically...' 'Automatischer Start...' 'Demarrage automatique...' 'Inicio automatico...' 'Avvio automatico...')"
    fi
  else
    title="$(words 'No compatible game found' 'Kein passendes Spiel gefunden' 'Aucun jeu compatible' 'No hay juego compatible' 'Nessun gioco compatibile')

$game_hint
USA Rev 1 / EUR / JPN

${invalid:0:72}
$(issue "$reason")"
  fi
  ask "$keys" "$title" "$bottom" "$auto"
  case $key in
    select) ;;
    x) lang=$(((lang+1)%5)); labels; echo "$lang" >"$O/launcher-language" || fail "$space" ;;
    l) selected=$(((selected+count-1)%count)) ;;
    r) selected=$(((selected+1)%count)) ;;
    y) uninstall ;;
    a) (( count )) && break; exit 0 ;;
    none) [[ $auto == auto ]] && break; exit 0 ;;
    *) exit 0 ;;
  esac
  auto=wait
done
fresh_prefix=
if (( fresh )); then fresh_prefix="2/3   "; fi
"$root/okarina-import" prepare "$rom" "$O" 2>&1 >"$tmp/import" |
  tee "$O/logs/import-last.txt" |
  stage "${fresh_prefix}$(words 'Checking game' 'Pruefe Spiel' 'Verification du jeu' 'Verificando juego' 'Verifica gioco')"
result=("${PIPESTATUS[@]}")
if (( result[0] || result[1] || result[2] )); then
  detail=$(tail -n 1 "$O/logs/import-last.txt")
  log "$detail"
  fail "$(issue "${detail#"okarina: $rom: "}")

$game_hint"
fi
if (( fresh )); then
  publish | stage "3/3   $(words Installing Installiere Installation Instalando Installazione)"
  result=("${PIPESTATUS[@]}")
  (( result[0] == 0 && result[1] == 0 )) || fail "$space"
fi
if [[ $previous != "${rom##*/}" ]]; then
  printf '%s\n' "${rom##*/}" >"$O/launcher-game" || fail "$space"
fi
# Pass the verified import directly to the player. Clean temporary files
# before exec, which does not run the shell's EXIT trap.
OKARINA_PREPARED=$(cat "$tmp/import") || fail "$space"
export OKARINA_PREPARED
rm -rf "$tmp"
exec sh "$O/run.sh" "$rom"
