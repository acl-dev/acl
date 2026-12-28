#include "stdafx.h"
#include "manage/http_client.h"
#include "master/master_stats.h"
#include <time.h>
#ifdef __linux__
#include <sys/socket.h>
#endif
#include "master/master_resource.h"

// Match complete group names, also for events from a previous topology.
static bool in_group(const std::string &lineage, const char *name)
{
	return master_resource_valid_group(name)
		&& ("/" + lineage + "/").find(std::string("/") + name + "/")
		!= std::string::npos;
}

bool http_client::handle_resource_list()
{
	return resource_query("resource_list");
}

bool http_client::handle_resource_stat()
{
	return resource_query("resource_stat");
}

bool http_client::handle_resource_alerts()
{
	return resource_query("resource_alerts");
}

bool http_client::handle_resource_history()
{
	return resource_query("resource_history");
}

struct ResourceSelector {
	bool group, path, by_pid;
	const char *value;
	long long pid;
	template <class T> bool matches(const T &entry) const
	{
		if (group && !in_group(entry.group_path, value))
			return false;
		if (by_pid && entry.pid != pid)
			return false;
		return !path || entry.conf == value;
	}
};

static int write_rows(acl::json &response, acl::json_node &rows,
	const ResourceSelector &filter, bool events, bool history, bool detail)
{
	if (events) {
		std::vector<ResourceEvent> entries;
		if (history)
			master_alert_history(entries);
		else
			master_alerts(entries);
		for (size_t i = 0; i < entries.size(); ++i) {
			const ResourceEvent &e = entries[i];
			bool skip = filter.path && e.kind == "group";
			if (skip || !filter.matches(e)) {
				continue;
			}
			acl::json_node &row = response.create_node();
			e.write(row);
			rows.add_child(row);
		}
		return 200;
	} else {
		int status = detail ? 404 : 200;
		std::vector<ResourceTarget> targets;
		master_resource_targets(targets);
		for (size_t i = 0; i < targets.size(); ++i) {
			const ResourceTarget &target = targets[i];
			// The selector is an exact identity, never a
			// filesystem path to open.
			if (!filter.matches(target))
				continue;
			acl::json_node &row = response.create_node();
			master_resource_stats(target, row, detail);
			rows.add_child(row);
			status = 200;
		}
		return status;
	}
}

bool http_client::resource_query(const char *cmd)
{
	bool detail = !strcmp(cmd, "resource_stat");
	bool history = !strcmp(cmd, "resource_history");
	bool events = history || !strcmp(cmd, "resource_alerts");
	acl::json response;
	acl::json_node &root = response.get_root();
	acl::json_node &rows = response.create_array();
#ifdef __linux__
	if (!strcmp(cmd, "resource_list"))
		root.add_number("online_groups", 1)
			.add_number("batch_moves", 1)
			.add_number("live_config", 1);
#endif
	int status = 400;
	const char *msg = "expected cmd and data object";
	acl::json_node *command = NULL, *data = NULL;
	if (json_.finish()) {
		command = json_.get_root()["cmd"];
		acl::json_node *field = json_.get_root()["data"];
		if (field)
			data = field->get_obj();
	}
	if (command && command->is_string() && !strcmp(command->get_text(), cmd)
		&& data && data->is_object()) {
		acl::json_node *key = data->first_child();
		const char *value =
			key && key->is_string() ? key->get_text() : NULL;
		bool group = key && key->tag_name()
			&& !strcmp(key->tag_name(), "group");
		bool path = key && key->tag_name()
			&& !strcmp(key->tag_name(), "path");
		bool by_pid = key && key->tag_name()
			&& !strcmp(key->tag_name(), "pid");
		const char *id =
			by_pid && key->is_number() ? key->get_text() : NULL;
		long long pid = id && !id[strspn(id, "0123456789")]
			? strtoll(id, NULL, 10)
			: 0;
		msg = detail || events
			? "expected one group, service path "
			"or positive worker pid"
			: "expected empty data";
		// The parser can return an untagged child for {}.
		bool empty = !key || data->to_string() == "{}";
		bool named = (group || path) && value && *value;
		bool selected = (named || (pid > 0 && pid <= 2147483647))
			&& !data->next_child();
		ResourceSelector filter = { group, path, by_pid, value, pid };
		bool valid = events
			? empty || (selected && (!path || *value == '/'))
			: (detail ? selected : empty);
		if (valid) {
			status = write_rows(response, rows, filter, events,
				history, detail);
			msg = status == 200 ? "ok" : "resource not found";
		}
	}
	root.add_number("status", status)
		.add_text("msg", msg)
		.add_number("timestamp", time(NULL))
		.add_child("data", rows);
	do_reply(status, cmd, root.to_string(), false);
	on_finish();
	return true;
}

bool http_client::handle_resource_overrides()
{
	return resource_change("resource_overrides", false);
}

bool http_client::handle_resource_audit()
{
	return resource_change("resource_audit", false);
}

bool http_client::handle_resource_set()
{
	return resource_change("resource_set", false);
}

bool http_client::handle_resource_reset()
{
	return resource_change("resource_reset", true);
}

static bool read_limits(acl::json_node &obj, ResourceSettings &patch)
{
	using acl::json_node;
	for (json_node *item = obj.first_child(); item;
		item = obj.next_child()) {
		if (!item->tag_name()
			|| (!item->is_string() && !item->is_number())
			|| !item->get_text() || strlen(item->get_text()) > 64
			|| strlen(item->tag_name()) > 40 || patch.size() >= 16
			|| patch.count(item->tag_name()))
			return false;
		patch[item->tag_name()] = item->get_text();
	}
	return !patch.empty();
}

// A write always selects exactly one node. Never use subtree matching here.
static int change_one(acl::json_node &data, const char *cmd, ResourceChange &c,
	bool &submitted, acl::json &response, acl::json_node &rows,
	const char *&msg)
{
	using acl::json_node;
	std::string group, path;
	long long pid = 0;
	ResourceSettings &patch = c.patch;
	bool reset = c.reset;
	bool audit = !strcmp(cmd, "resource_audit");
	bool query = audit || !strcmp(cmd, "resource_overrides");
	bool reason = false;
	if (audit && data["transaction"] && data["transaction"]->is_string()) {
		const char *tx = data["transaction"]->get_text();
		if (!tx || !*tx || strlen(tx) > 96 || !data.first_child()
			|| data.next_child())
			return 400;
		master_policy_query(
			true, std::string("tx:") + tx, response, rows);
		msg = "ok";
		return 200;
	}
	if (query && data.to_string() == "{}") {
		master_policy_query(audit, "", response, rows);
		msg = "ok";
		return 200;
	}
	msg = "expected one group, absolute path or positive "
	"pid and limits only for resource_set";
	for (json_node *v = data.first_child(); v; v = data.next_child()) {
		if (!v->tag_name())
			return 400;
		std::string key = v->tag_name();
		if (!query && key == "mode" && c.mode.empty() && v->is_string()
			&& v->get_text()) {
			c.mode = v->get_text();
			if (c.mode != "permanent" && c.mode != "temporary"
				&& c.mode != "timed"
				&& !(reset && c.mode == "all"))
				return 400;
			continue;
		}
		if (!query && key == "reason" && !reason && v->is_string()
			&& v->get_text()) {
			reason = true;
			c.reason = v->get_text();
			if (c.reason.size() > 256)
				return 400;
			continue;
		}
		if (!query && !reset && key == "ttl" && !c.ttl
			&& (v->is_number() || v->is_string())) {
			const char *seconds = v->get_text();
			if (!seconds || seconds[strspn(seconds, "0123456789")])
				return 400;
			c.ttl = strtoll(seconds, NULL, 10);
			if (c.ttl < 1 || c.ttl > 31536000)
				return 400;
			continue;
		}
		if (!query && key == "limits") {
			json_node *obj = v->get_obj();
			if (reset || !patch.empty() || !obj
				|| !obj->is_object())
				return 400;
			if (!read_limits(*obj, patch))
				return 400;
			continue;
		}
		if (pid || !path.empty() || !group.empty())
			return 400;
		const char *value = v->get_text();
		if (!value || !*value)
			return 400;
		if (key == "group" && v->is_string()
			&& master_resource_valid_group(value))
			group = value;
		else if (key == "path" && v->is_string() && *value == '/')
			path = value;
		else if (key == "pid" && v->is_number()
			&& !value[strspn(value, "0123456789")]) {
			pid = strtoll(value, NULL, 10);
			if (pid < 1 || pid > 2147483647)
				return 400;
		} else
			return 400;
	}
	if (!pid && path.empty() && group.empty())
		return 400;
	if (path.size() > 4096)
		return 400;
	ResourceTarget selector;
	selector.pid = (int)pid;
	selector.group = group;
	selector.conf = path;
	c.key = master_policy_key(selector);
	if (query) {
		master_policy_query(audit, c.key, response, rows);
		msg = "ok";
		return 200;
	}
	if (!reset && patch.empty())
		return 400;
	if (c.mode.empty())
		c.mode = reset ? "all" : c.ttl ? "timed" : "temporary";
	if (!reset && (c.mode == "timed") != (c.ttl > 0)) {
		msg = "timed mode requires ttl in "
		"seconds, other modes forbid ttl";
		return 400;
	}
	submitted = true;
	int status = master_policy_change(c, msg);
	if (status == 200) {
		std::vector<ResourceTarget> targets;
		master_resource_targets(targets);
		for (size_t i = 0; i < targets.size(); ++i) {
			if (master_policy_key(targets[i]) != c.key)
				continue;
			acl::json_node &row = response.create_node();
			master_resource_stats(targets[i], row, true);
			rows.add_child(row);
			break;
		}
	}
	return status;
}

static std::string change_source(ACL_VSTREAM *stream)
{
#ifdef __linux__
	struct ucred cred;
	socklen_t len = sizeof(cred);
	if (!getsockopt(ACL_VSTREAM_SOCK(stream), SOL_SOCKET, SO_PEERCRED,
		    &cred, &len)
		&& cred.pid > 0) {
		char id[80];
		snprintf(id, sizeof(id), "uid=%u pid=%d", cred.uid, cred.pid);
		return id;
	}
#endif
	const char *peer = ACL_VSTREAM_PEER(stream);
	return peer && *peer ? peer : "unknown";
}

bool http_client::resource_change(const char *cmd, bool reset)
{
	acl::json response;
	acl::json_node &root = response.get_root();
	acl::json_node &rows = response.create_array();
	int status = 400;
	const char *msg = "expected POST with matching cmd and data object";
	if (!strcmp(http_hdr_req_method(hdr_req_), "POST") && json_.finish()) {
		acl::json_node *command = json_.get_root()["cmd"];
		acl::json_node *field = json_.get_root()["data"];
		acl::json_node *data = field ? field->get_obj() : NULL;
		if (command && command->is_string()
			&& !strcmp(command->get_text(), cmd) && data
			&& data->is_object()) {
			ResourceChange c;
			c.reset = reset;
			c.source = change_source(acl_aio_vstream(conn_));
			bool submitted = false;
			status = change_one(
				*data, cmd, c, submitted, response, rows, msg);
			if (!submitted && status == 400
				&& (reset || !strcmp(cmd, "resource_set")))
				master_policy_rejected(c, msg);
		}
	}
	root.add_number("status", status)
		.add_text("msg", msg)
		.add_number("timestamp", time(NULL))
		.add_child("data", rows);
	do_reply(status, cmd, root.to_string(),
		reset || !strcmp(cmd, "resource_set"));
	on_finish();
	return true;
}

#ifdef __linux__
static bool batch_paths(acl::json_node &value, ResourceSettings &args)
{
	acl::json_node *paths = value.get_obj();
	if (!paths || !paths->is_array())
		return false;
	unsigned n = 0;
	for (acl::json_node *item = paths->first_child(); item;
		item = paths->next_child()) {
		if (!item->is_string() || !item->get_text() || n >= 32)
			return false;
		char key[32];
		snprintf(key, sizeof(key), "path%u", n++);
		if (!args.emplace(key, item->get_text()).second)
			return false;
	}
	return n > 0;
}

static bool read_topology(
	acl::json_node &data, const char *cmd, ResourceSettings &args)
{
	for (acl::json_node *v = data.first_child(); v; v = data.next_child()) {
		const char *key = v->tag_name();
		if (!key)
			return false;
		if (!strcmp(key, "paths")
			&& !strcmp(cmd, "resource_service_batch")) {
			if (!batch_paths(*v, args))
				return false;
			continue;
		}
		if (!v->is_string() && !v->is_number())
			return false;
		const char *text = v->get_text();
		if (!text || !*text || args.size() >= 72
			|| !args.emplace(key, text).second)
			return false;
	}
	return true;
}
#endif

bool http_client::handle_topology()
{
	const char *cmd = http_hdr_req_param(hdr_req_, "cmd");
	const char *msg = "requires a local privileged Unix socket";
	int status = 403;
	std::string tx;
#ifdef __linux__
	struct ucred peer;
	socklen_t size = sizeof(peer);
	int fd = ACL_VSTREAM_SOCK(acl_aio_vstream(conn_));
	if (!getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size)
		&& peer.pid > 0 && (!peer.uid || peer.uid == geteuid())
		&& !strcmp(http_hdr_req_method(hdr_req_), "POST")
		&& json_.finish()) {
		acl::json_node *op = json_.get_root()["cmd"],
			       *v = json_.get_root()["data"];
		acl::json_node *data = v ? v->get_obj() : NULL;
		status = 400;
		msg = "invalid topology request";
		if (op && op->is_string() && op->get_text()
			&& !strcmp(cmd, op->get_text()) && data
			&& data->is_object()) {
			ResourceSettings args;
			bool valid = read_topology(*data, cmd, args);
			char who[80];
			snprintf(who, sizeof(who), "uid=%u pid=%d",
				peer.uid, peer.pid);
			status = valid
				? master_topology(cmd, args, who, msg, tx)
				: 400;
		}
	}
#endif
	acl::json response;
	if (!tx.empty())
		response.get_root().add_text("transaction", tx.c_str());
	response.get_root()
		.add_number("status", status)
		.add_text("msg", msg)
		.add_number("timestamp", time(NULL))
		.add_child("data", response.create_array());
	do_reply(status, cmd, response.get_root().to_string(), true);
	on_finish();
	return true;
}
