#!/bin/sh
# Run from the source root after staging the daemon and master_ctl.
set -eu
stage=${1:?missing package root}
prefix=/opt/soft/acl-master
home=$stage$prefix
conf=$home/conf
test -f "$conf/main.cf"
for file in "$conf"/master_web.access*; do
    if [ -e "$file" ] || [ -L "$file" ]; then
        echo "Refusing to package local Web credentials or policy" >&2
        exit 1
    fi
done
(
    cd app/master/tools/master_web
    MASTER_PATH= sh setup.sh "$stage" "$prefix"
)
# Both the rollback journal and service edits require trusted directories.
chmod go-w "$conf" "$conf/service"
for service in master_ctld master_monitor; do
    source_dir=app/master/tools/$service
    install -m 755 "$source_dir/$service" "$home/libexec/$service"
    # Do not ship the example recipient or an external guard destination.
    # Keep the inherited Unix listener across monitor startup.
    sed -e 's/master_reuseport = yes/master_reuseport = no/' \
        -e "s|{install_path}|$prefix|g" \
        -e '/^[[:space:]]*master_notify_recipients[[:space:]]*=/d' \
        -e 's/master.domain:8390/127.0.0.1:8390/g' \
        "$source_dir/$service.cf" > "$conf/service/$service.cf"
    chmod 600 "$conf/service/$service.cf"
done
install -m 755 packaging/master-init.sh "$home/sh/master-init.sh"
install -d -m 755 "$home/doc"
install -m 644 app/master/doc/*.md "$home/doc/"
# Only change staged package defaults. Keep the standalone daemon opt-in.
sed -e 's/^#resource_group_directory = /resource_group_directory = /' \
    -e 's/^#resource_prometheus = 0$/resource_prometheus = 1/' \
    "$conf/main.cf" > "$conf/main.cf.new"
grep -qx "resource_group_directory = $prefix/conf/resource" "$conf/main.cf.new"
grep -qx 'resource_prometheus = 1' "$conf/main.cf.new"
chmod 600 "$conf/main.cf.new"
mv "$conf/main.cf.new" "$conf/main.cf"
