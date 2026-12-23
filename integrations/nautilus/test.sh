#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -Wall -Wextra -Werror nautilus.c test-host.c $(pkg-config --cflags --libs gtk4) -o "$tmp/test host"
export HOME="$tmp" XDG_RUNTIME_DIR="$tmp" XDG_DATA_HOME="$tmp/data" XDG_CONFIG_HOME="$tmp/config" XDG_CACHE_HOME="$tmp/cache"
export LC_ALL=C NO_AT_BRIDGE=1 GDK_BACKEND=broadway BROADWAY_DISPLAY=:17 GTK_A11Y=none GSK_RENDERER=cairo GIO_USE_VFS=local
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
export XDG_DATA_DIRS=/usr/share
dbus-run-session -- bash -eu -o pipefail <<'TEST'
name=org.gnome.NautilusPreviewer
path=/org/gnome/NautilusPreviewer
binary="$HOME/test host"
service="$XDG_DATA_HOME/dbus-1/services/$name.service"
gtk4-broadwayd --unixsocket="$HOME/http4" :17 &
gtk4pid=$!
trap 'kill "$gtk4pid" ${gtk3pid:-} ${monitor:-} 2>/dev/null || true' EXIT
manage() { ./previewer --binary "$binary" "$@"; }
reload() { gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.ReloadConfig >/dev/null; }
call() { gdbus call --session --dest "$name" --object-path "$path" --method "$@"; }
owner() { gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.NameHasOwner "$name"; }
wait_owner() {
    for i in {1..100}; do
        if [[ $(owner) == "($1,)" ]]; then return; fi
        sleep 0.05
    done
    exit 1
}
refuse() { if manage "$@" 2>"$HOME/error"; then exit 1; fi; }
mkdir -p "$(dirname "$service")"
echo '# tiers' > "$service"
refuse enable --replace-sushi
refuse disable
grep -qx '# tiers' "$service"
rm "$service"
reload
if [[ -x /usr/libexec/org.gnome.NautilusPreviewer ]] && command -v broadwayd >/dev/null; then
    refuse enable
    grep -q 'replace-sushi' "$HOME/error"
    broadwayd --unixsocket="$HOME/http3" :18 &
    gtk3pid=$!
    sleep 0.2
    BROADWAY_DISPLAY=:18 SUSHI_PERSIST=1 /usr/libexec/org.gnome.NautilusPreviewer &
    sushi=$!
    wait_owner true
    refuse enable --replace-sushi
    grep -q 'in use' "$HOME/error"
    timeout 4 "$binary" 2>"$HOME/error"
    grep -q 'name unavailable' "$HOME/error"
    kill "$sushi"
    wait_owner false
fi
manage enable --replace-sushi
reload
call org.freedesktop.DBus.Peer.Ping
call org.freedesktop.DBus.Properties.Get "${name}2" Visible | grep -q false
stdbuf -oL gdbus monitor --session --dest "$name" --object-path "$path" > "$HOME/log" &
monitor=$!
for i in {1..100}; do grep -q 'owned by' "$HOME/log" && break; sleep 0.02; done
call "${name}2.ShowFile" file:///tmp/a x11:0 true test-token
call org.freedesktop.DBus.Properties.Get "${name}2" Visible | grep -q true
call "${name}2.ShowFile" sftp://example.invalid/b x11:f true ''
call org.freedesktop.DBus.Properties.Get "${name}2" ParentHandle | grep -q x11:f
call "${name}2.ShowFile" sftp://example.invalid/b x11:f false ''
call "${name}2.ShowFile" sftp://example.invalid/b x11:f true ''
wait_owner false
for dir in 2 3 4 5; do
    [[ $(grep -c "SelectionEvent (uint32 $dir," "$HOME/log") == 3 ]]
done
grep -q 'PropertiesChanged.*Visible.*false' "$HOME/log"
call "${name}2.ShowFile" file:///tmp/b x11:0 true ''
call "${name}2.Close"
wait_owner false
manage disable
reload
[[ ! -e "$service" ]]
manage status
if [[ -n ${gtk3pid:-} ]]; then
    dbus-update-activation-environment BROADWAY_DISPLAY=:18
    call org.freedesktop.DBus.Peer.Ping
    gdbus introspect --session --dest "$name" --object-path "$path" | grep "SelectionEvent(q"
fi
echo 'Nautilus D-Bus OK'
TEST
