#include "stdafx.h"
#include "manage/http_client.h"
#include "master/master_stats.h"
#include <time.h>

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

bool http_client::resource_query(const char *cmd)
{
	bool detail = !strcmp(cmd, "resource_stat");
	bool history = !strcmp(cmd, "resource_history");
	bool events = history || !strcmp(cmd, "resource_alerts");
	acl::json response;
	acl::json_node &root = response.get_root();
	acl::json_node &rows = response.create_array();
	int status = 400;
	const char *msg = "expected cmd and data object";
	acl::json_node *command = NULL, *data = NULL;
	if (json_.finish()) {
		command = json_.get_root()["cmd"];
		acl::json_node *field = json_.get_root()["data"];
		if (field) data = field->get_obj();
	}
	if (command && command->is_string() && !strcmp(command->get_text(), cmd)
		&& data && data->is_object()) {
		acl::json_node *key = data->first_child();
		const char *value = key && key->is_string() ? key->get_text() : NULL;
		bool group = key && key->tag_name() && !strcmp(key->tag_name(), "group");
		bool path = key && key->tag_name() && !strcmp(key->tag_name(), "path");
		msg = detail || events ? "expected one group or service path" : "expected empty data";
		// The ACL parser represents {} with an untagged placeholder child.
		bool empty = !key || data->to_string() == "{}";
		bool selected = (group || path) && value && *value && !data->next_child();
		if (events && (empty || (selected && (!path || *value == '/')))) {
			std::vector<ResourceEvent> entries;
			if (history) master_alert_history(entries);
			else master_alerts(entries);
			for (size_t i = 0; i < entries.size(); ++i) {
				const ResourceEvent &e = entries[i];
				if (group && e.group != value) continue;
				if (path && (e.kind != "service" || e.conf != value)) continue;
				acl::json_node &row = response.create_node();
				e.write(row);
				rows.add_child(row);
			}
			status = 200;
			msg = "ok";
		} else if (!events && (detail ? selected : empty)) {
			status = detail ? 404 : 200;
			std::vector<ResourceTarget> targets;
			master_resource_targets(targets);
			for (size_t i = 0; i < targets.size(); ++i) {
				const ResourceTarget &target = targets[i];
				// The selector is an exact identity, never a filesystem path to open.
				if (group && target.group != value) continue;
				if (path && target.conf != value) continue;
				acl::json_node &row = response.create_node();
				master_resource_stats(target, row, detail);
				rows.add_child(row);
				status = 200;
			}
			msg = status == 200 ? "ok" : "resource not found";
		}
	}
	root.add_number("status", status).add_text("msg", msg)
		.add_number("timestamp", time(NULL)).add_child("data", rows);
	do_reply(status, cmd, root.to_string(), false);
	on_finish();
	return true;
}
