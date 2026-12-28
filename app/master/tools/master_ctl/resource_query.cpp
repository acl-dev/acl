#include "stdafx.h"
#include "resource_query.h"
#include <unistd.h>
#include <time.h>
#include <string>
#include <set>

using std::string;
using acl::json_node;

static const char *field(json_node &row, const char *key)
{
	json_node *value = row[key];
	return value && !value->is_null() && value->get_text() && *value->get_text()
		? value->get_text() : "-";
}

static string capacity(const char *text)
{
	if (*text == '-' || !strcmp(text, "max")) return text;
	char buf[48];
	snprintf(buf, sizeof(buf), "%.1f", strtod(text, NULL) / (1024 * 1024));
	return buf;
}

static void print_rows(json_node &rows, bool detail)
{
	printf("%-9s %-12s %-8s %-6s %-16s %-19s %-12s %-6s %s\n",
		"KIND", "STATE", "SERVICES", "PROCS", "CPU%/LIMIT%", "MEM MiB/LIMIT",
		"TASKS/LIMIT", "KILLS", "GROUP / SERVICE CONFIG");
	for (json_node *row = rows.first_child(); row; row = rows.next_child()) {
		string cpu = string(field(*row, "cpu_usage_percent")) + "/"
			+ field(*row, "cpu_limit_percent");
		string mem = capacity(field(*row, "memory_current")) + "/"
			+ capacity(field(*row, "memory_max"));
		string tasks = string(field(*row, "tasks_current")) + "/" + field(*row, "tasks_max");
		string name = field(*row, (*row)["group_path"] ? "group_path" : "group");
		if ((*row)["pid"]) name += string(" pid=") + field(*row, "pid");
		if ((*row)["conf"]) name += string("  ") + field(*row, "conf");
		printf("%-9s %-12s %-8s %-6s %-16s %-19s %-12s %-6s %s\n",
			field(*row, "kind"), field(*row, "state"), field(*row, "services"),
			field(*row, "proc_total"), cpu.c_str(), mem.c_str(), tasks.c_str(),
			field(*row, "oom_kill"), name.c_str());
	}
	if (!detail) return;
	for (json_node *row = rows.first_child(); row; row = rows.next_child()) {
		printf("\n[%s]\n", field(*row, (*row)["conf"] ? "conf" : "group"));
		for (json_node *v = row->first_child(); v; v = row->next_child()) {
			if (v->tag_name() && !v->is_null() && v->get_text() && *v->get_text())
				printf("  %-34s %s\n", v->tag_name(), v->get_text());
		}
	}
}

static void print_events(json_node &rows)
{
	printf("%-19s %-8s %-10s %-8s %-22s %s\n",
		"TIME", "KIND", "EVENT", "METRIC", "USE%/LIMIT% OR OOM/KILL", "GROUP / CONFIG");
	bool empty = true;
	for (json_node *row = rows.first_child(); row; row = rows.next_child()) {
		if (!(*row)["timestamp"]) continue;
		empty = false;
		time_t when = (time_t) strtoll(field(*row, "timestamp"), NULL, 10);
		char stamp[32] = "-";
		struct tm tm;
		if (localtime_r(&when, &tm)) strftime(stamp, sizeof(stamp), "%F %T", &tm);
		bool oom = !strcmp(field(*row, "event"), "oom");
		string value = string(field(*row, oom ? "oom_delta" : "usage_percent")) + "/"
			+ field(*row, oom ? "oom_kill_delta" : "threshold_percent");
		if ((*row)["pid"]) value += string(" pid=") + field(*row, "pid");
		if (oom) value += string(" local=") + field(*row, "local_oom_delta");
		printf("%-19s %-8s %-10s %-8s %-22s %s  %s\n", stamp,
			field(*row, "kind"), field(*row, "event"), field(*row, "metric"),
			value.c_str(), field(*row, (*row)["group_path"] ? "group_path" : "group"), field(*row, "conf"));
	}
	if (empty) puts("No matching alerts.");
}

bool resource_query(const char *server, const char *cmd, const char *selector,
	bool json_output, unsigned interval, const std::vector<string> &limits)
{
	bool set = !strcmp(cmd, "resource_set");
	bool batch = !strcmp(cmd, "resource_service_batch");
	bool online = batch || !strncmp(cmd, "resource_group_", 15)
		|| !strcmp(cmd, "resource_config_check")
		|| !strcmp(cmd, "resource_config_apply")
		|| !strcmp(cmd, "resource_service_move") || !strcmp(cmd, "resource_migrate_check");
	bool modify = online || set || !strcmp(cmd, "resource_reset");
	if (modify && (interval || (set && limits.empty()))) {
		fprintf(stderr, "resource_set TARGET key=value ... | resource_reset TARGET (no -w)\n");
		return false;
	}
	bool detail = modify || !strcmp(cmd, "resource_stat");
	bool events = !strcmp(cmd, "resource_alerts") || !strcmp(cmd, "resource_history");
	if (detail && (!selector || !*selector)) {
		fprintf(stderr, "resource command requires a group name, absolute service path or pid:NUMBER\n");
		return false;
	}
	acl::json request;
	json_node &data = request.create_node();
	if (selector && !strcmp(cmd, "resource_audit") && !strncmp(selector, "tx:", 3))
		data.add_text("transaction", selector + 3);
	else if (selector && !strncmp(selector, "pid:", 4)) {
		const char *id = selector + 4;
		long long pid = strtoll(id, NULL, 10);
		if (pid <= 0 || pid > 2147483647 || id[strspn(id, "0123456789")]) return false;
		data.add_number("pid", pid);
	} else if (selector && *selector) data.add_text(*selector == '/' ? "path" : "group", selector);
	if (modify) {
		json_node &fields = request.create_node();
		std::set<string> seen;
		unsigned paths = 0;
		for (size_t i = 0; i < limits.size(); ++i) {
			if (batch && !limits[i].empty() && limits[i][0] == '/') {
				char key[32];
				snprintf(key, sizeof(key), "path%u", paths++);
				data.add_text(key, limits[i].c_str());
				continue;
			}
			size_t eq = limits[i].find('=');
			string key = limits[i].substr(0, eq);
			if (eq == string::npos || !eq || eq + 1 == limits[i].size() || !seen.insert(key).second) {
				fprintf(stderr, "expected unique key=value arguments\n");
				return false;
			}
			const char *value = limits[i].c_str() + eq + 1;
			if (online || key == "mode" || key == "reason" || (set && key == "ttl"))
				data.add_text(key.c_str(), value);
			else if (set) fields.add_text(key.c_str(), value);
			else return false;
		}
		if (set) data.add_child("limits", fields);
	}
	request.get_root().add_text("cmd", cmd).add_child("data", data);
	const acl::string &body = request.get_root().to_string();
	acl::string url;
	url.format("/?cmd=%s", cmd);
	do {
		acl::http_request conn(server, 30, 30);
		conn.request_header().set_url(url).set_keep_alive(false).set_content_type("text/json");
		acl::json response;
		if (!conn.request(body.c_str(), body.size()) || !conn.get_body(response)
			|| !response.finish()) {
			fprintf(stderr, "%s: no valid response from %s\n", cmd, server);
			return false;
		}
		json_node &root = response.get_root();
		json_node *status = root["status"], *list = root["data"];
		json_node *rows = list ? list->get_obj() : NULL;
		if (!json_output && root["transaction"]) printf("transaction %s\n", field(root, "transaction"));
		if (json_output) printf("%s\n", root.to_string().c_str());
		if (!status || !status->get_int64() || *status->get_int64() != 200
			|| !rows || !rows->is_array()) {
			fprintf(stderr, "%s: %s\n", cmd, field(root, "msg"));
			return false;
		}
		if (!json_output && online) puts(field(root, "msg"));
		else if (!json_output) {
			if (interval) printf("\n[timestamp %s]\n", field(root, "timestamp"));
			if (!strcmp(cmd, "resource_overrides") || !strcmp(cmd, "resource_audit")) {
				bool any = false;
				for (json_node *row = rows->first_child(); row; row = rows->next_child()) {
					if (!(*row)["target"]) continue;
					any = true;
					printf("[%s]\n", field(*row, "target"));
					for (json_node *v = row->first_child(); v; v = row->next_child())
						if (v->tag_name() && strcmp(v->tag_name(), "target")
							&& v->get_text() && *v->get_text())
							printf("  %-18s %s\n", v->tag_name(), v->get_text());
				}
				if (!any) puts("No matching records.");
			} else if (events) print_events(*rows);
			else print_rows(*rows, detail);
		}
		fflush(stdout);
		if (interval) sleep(interval);
	} while (interval);
	return true;
}
