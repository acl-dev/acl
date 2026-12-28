#!/bin/sh
# Called on the target. A macOS volume prefix must not enter configuration.
set -eu
umask 077
prefix=/opt/soft/acl-master
home=${1:-}$prefix
conf=$home/conf
access=$conf/master_web.access

# Never follow a link when creating privileged files.
missing() {
    if [ -L "$1" ]; then
        echo "Unexpected symbolic link: $1" >&2
        exit 1
    fi
    [ ! -e "$1" ]
}

# Upgrades may retain directories installed with a permissive build umask.
for dir in "$conf" "$conf/service"; do
    if ! missing "$dir"; then
        test -d "$dir"
        chmod go-w "$dir"
    fi
done

if missing "$conf/resource"; then
    mkdir "$conf/resource"
fi
test -d "$conf/resource"
if missing "$access"; then
    "$home/sbin/master_web" init "$access"
fi

if missing "$access.deploy"; then
    groups=$(awk '
        /^[[:space:]]*resource_group_directory[[:space:]]*=/ {
            sub(/^[^=]*=[[:space:]]*/, "")
            sub(/[[:space:]]*$/, "")
            print
        }' "$conf/main.cf")
    case "$groups" in
        *[[:space:]]*|*'#'*) echo "Check resource_group_directory" >&2 ;;
        /*)
            (set -C; printf 'groups local %s\n' "$groups" > "$access.deploy")
            ;;
        *) echo "Set resource_group_directory to enable groups" >&2 ;;
    esac
fi

if missing "$access.configs"; then
    (
        set -C
        {
            echo "local main $prefix/conf/main.cf"
            for service in master_web master_ctld master_monitor; do
                echo "local $service $prefix/conf/service/$service.cf"
            done
        } > "$access.configs"
    )
fi
