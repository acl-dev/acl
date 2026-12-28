#!/bin/bash
# Run as a regular user on Ubuntu with busybox-static and user namespaces.
# Only use trusted ACL packages.
# Arguments: previous DEB, new DEB.
set -eu
old=$(realpath "${1:?old DEB required}")
new=$(realpath "${2:?new DEB required}")
if [ "$(id -u)" != 0 ]; then
    exec unshare --user --map-root-user --net bash "$0" "$old" "$new"
fi
# Require a single mapped, non-privileged host account.
awk 'NR == 1 && $1 == 0 && $2 != 0 && $3 == 1 { ok=1 }
    END { exit !(ok && NR == 1) }' /proc/self/uid_map
lab=$(mktemp -d)
trap 'rm -rf "$lab"' EXIT
export LC_ALL=C
setup_root() {
    root="$lab/$1"
    conf="$root/opt/soft/acl-master/conf"
    web="$conf/service/master_web.cf"
    mkdir -p "$root"/{dev,bin,tmp,etc,var/lib/dpkg/{info,updates,triggers}}
    touch "$root/var/lib/dpkg/status" "$root/dev/null"
    head -c 4096 /dev/urandom >"$root/dev/urandom"
    cp "$(command -v busybox)" "$root/bin/"
    for app in sh awk cat chmod mkdir mv rm sed cmp rmdir; do
        ln -s busybox "$root/bin/$app"
    done
    cp "$(command -v dpkg)" "$root/bin/"
    # Use the same runtime dependencies as the packaged binary.
    ldd /usr/bin/dpkg "$lab/pkg/opt/soft/acl-master/sbin/master_web" |
        awk '/=> \// { print $3 } $1 ~ /^\// && NF > 1 { print $1 }' |
        sort -u | while read -r lib; do
            cp -L --parents "$lib" "$root"
        done
}
run_dpkg() {
    dpkg --root="$root" "$@" </dev/null >"$lab/result" 2>&1 ||
        { cat "$lab/result"; exit 1; }
    if grep -Fq 'Configuration file ' "$lab/result"; then
        cat "$lab/result"
        exit 1
    fi
}
save_settings() {
    echo '# user change' >>"$conf/main.cf"
    sha256sum "$conf"/master_web.access{,.deploy} "$conf/main.cf" >"$lab/sums"
}
check_settings() {
    sha256sum -c --quiet "$lab/sums"
    test -s "$conf/web/index.html"
    test -s "$web"
}
dpkg-deb -x "$new" "$lab/pkg"
setup_root fresh
run_dpkg -i "$new"
grep -qx 'resource_prometheus = 1' "$conf/main.cf"
sed -i 's/^resource_prometheus = 1$/resource_prometheus = 0/' "$conf/main.cf"
grep -q 'web_root = /opt/soft/acl-master/conf/web' "$web"
save_settings
echo '# user change' >>"$web"
sha256sum "$web" >>"$lab/sums"
run_dpkg -i "$new"
check_settings
echo 'OK fresh install and same-version reinstall'

setup_root stock
run_dpkg -i "$old"
sha256sum "$conf/main.cf" >"$lab/sums"
run_dpkg -i "$new"
check_settings
echo 'OK upgrade preserved unmodified old defaults'

setup_root upgrade
run_dpkg -i "$old"
sed -i '/^#*resource_prometheus[[:space:]]*=/d' "$conf/main.cf"
echo 'resource_prometheus = 0' >>"$conf/main.cf"
save_settings
echo '# user change' >>"$web"
sha256sum "$web" >>"$lab/sums"
run_dpkg -i "$new"
check_settings
echo 'OK upgrade preserved edits and credentials'

setup_root removed
run_dpkg -i "$old"
save_settings
run_dpkg -r acl-master
rm "$web"
run_dpkg -i "$new"
check_settings
cmp "$web" "$root/usr/share/acl-master/defaults/master_web.cf"
echo 'OK remove, delete, reinstall without input'
