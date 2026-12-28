#!/bin/sh
set -eu
umask 077
case $# in
    1) stage=; dest=$1 ;;
    2) stage=$1; dest=$2 ;;
    *) echo "usage: $0 [staging_directory] /absolute/install_path" >&2; exit 1 ;;
esac
case "$dest" in
    /*) ;;
    *) echo 'install_path must be absolute' >&2; exit 1 ;;
esac
case "$dest" in
    *[!A-Za-z0-9_./-]*) echo 'unsupported characters in install_path' >&2; exit 1 ;;
esac
root=$stage$dest
master=${MASTER_PATH:-$dest}
case "$master" in
    /*) ;;
    *) echo 'MASTER_PATH must be absolute' >&2; exit 1 ;;
esac
services=$stage$master/conf/service
cfg=$services/master_web.cf
if [ -e "$root/conf/master_web.cf" ]; then
    echo "Migrate $root/conf/master_web.cf to $cfg first." >&2
    echo "Update access maps and remove the old services.cf entry." >&2
    exit 1
fi
mkdir -p "$services"
mkdir -p "$root/sbin" "$root/conf" "$root/var/log" "$root/var/pid"
tmp=$(mktemp -d "$root/.web.XXXXXXXX")
trap 'rm -f "$tmp/master_web" "$tmp/master_web.cf" "$tmp"/asset; rmdir "$tmp"' EXIT
mkdir -p "$root/conf/web"
chmod 755 "$root/conf/web"
for file in index.html logo.svg style.css app.js en.js help.js \
    markdown-it.min.js; do
    install -m 644 "web/$file" "$tmp/asset"
    mv -f "$tmp/asset" "$root/conf/web/$file"
done
install -m 755 master_web "$tmp/master_web"
mv -f "$tmp/master_web" "$root/sbin/master_web"
if [ ! -e "$cfg" ]; then
    sed "s|{install_path}|$dest|g" master_web.cf > "$tmp/master_web.cf"
    mv "$tmp/master_web.cf" "$cfg"
fi
# Generate credentials only on the target host. Never package a shared token.
if [ -n "$stage" ]; then
    echo "On the target run $dest/sbin/master_web init $dest/conf/master_web.access"
    exit 0
fi
if [ -f ../../doc/README.md ]; then
    install -d -m 755 "$root/doc"
    install -m 644 ../../doc/*.md "$root/doc/"
fi
access=$root/conf/master_web.access
if [ ! -e "$access" ]; then
    "$root/sbin/master_web" init "$access"
fi
echo "Service config: $cfg"
echo "acl_master scans $master/conf/service on startup or reload."
echo "Check the node address in $access before signing in."
