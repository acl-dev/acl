#include "stdafx.h"
#include "console.h"
#include <algorithm>
#include <climits>
#include <spawn.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/file.h>
#include <dirent.h>
#include <sstream>
#include <set>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#ifdef __linux__
#include <sys/socket.h>
#include <sys/un.h>
#endif

extern char* web_access_file;
extern char* web_doc_root;
using acl::json_node;
using std::string;

namespace
{
typedef std::set<string> Names;
typedef std::map<string, string> Strings;
struct Account {
	string name, roles, nodes, groups;
};
struct Access {
	Strings nodes;
	std::map<string, Strings> catalog;
	Account user;
};

string filename()
{
	const char* p = getenv("MASTER_WEB_ACCESS");
	if (p && *p)
		return p;
	return web_access_file ? web_access_file : "master_web.access";
}

bool contains(const string& csv, const string& name)
{
	return !name.empty() && name.find(',') == string::npos &&
		("," + csv + ",").find("," + name + ",") != string::npos;
}

bool name_ok(const string& s)
{
	static const char allowed[] =
		"abcdefghijklmnopqrstuvwxyz"
		"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
	return !s.empty() && s.size() <= 128 &&
		s.find_first_not_of(allowed) == string::npos;
}

bool matches(const string& token, const string& given)
{
	if (token.size() != given.size())
		return false;
	volatile unsigned diff = 0;
	for (size_t i = 0; i < token.size(); ++i)
		diff |= token[i] ^ given[i];
	return diff == 0;
}

bool trusted(int fd)
{
	struct stat st;
	return fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) &&
		st.st_nlink == 1 &&
		(st.st_uid == geteuid() || st.st_uid == 0) &&
		!(st.st_mode & 0077);
}

bool load(Access& a, const string& token)
{
	int fd = open(filename().c_str(),
		O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0)
		return false;
	FILE* fp = trusted(fd) ? fdopen(fd, "r") : NULL;
	if (!fp) {
		close(fd);
		return false;
	}
	Names names, keys;
	bool ok = true;
	char buf[4096];
	while (ok && fgets(buf, sizeof(buf), fp)) {
		if (!strchr(buf, '\n') && !feof(fp)) {
			ok = false;
			break;
		}
		std::istringstream line(buf);
		string type, id, value, extra;
		if (!(line >> type) || type[0] == '#')
			continue;
		if (!(line >> id >> value) || !name_ok(id)) {
			ok = false;
			break;
		}
		if (type == "node") {
			ok = a.nodes.insert(std::make_pair(id, value)).second;
		} else if (type == "service") {
			string path;
			ok = (line >> path) && path[0] == '/' &&
				a.catalog[id].emplace(path, value).second;
		} else if (type == "user") {
			Account u;
			u.name = id;
			u.roles = value;
			string key;
			ok = (line >> u.nodes >> key) && key.size() == 64 &&
				key.find_first_not_of("0123456789abcdef") ==
				string::npos &&
				names.insert(id).second &&
				keys.insert(key).second;
			if (!(line >> u.groups))
				u.groups = "*";
			if (ok && matches(key, token))
				a.user = u;
		} else
			ok = false;
		if (line >> extra)
			ok = false;
	}
	ok = ok && !ferror(fp) && !a.nodes.empty() && !names.empty();
	fclose(fp);
	return ok;
}

bool send(HttpResponse& res, int code, const string& body,
	const char* mime = "application/json; charset=utf-8")
{
	res.setStatus(code);
	res.setContentType(mime);
	res.setContentLength(body.size());
	return res.write(body.data(), body.size());
}

bool error(HttpResponse& res, int code, const char* message)
{
	acl::json json;
	json.get_root().add_number("status", code).add_text("msg", message);
	send(res, code, json.get_root().to_string().c_str());
	return false;
}

string field(json_node& obj, const char* key)
{
	json_node* v = obj[key];
	return v && (v->is_string() || v->is_number()) && v->get_text()
		? v->get_text()
		: "";
}

json_node* rows(acl::json& reply)
{
	json_node* v = reply.get_root()["data"];
	return v && v->get_obj() && v->get_obj()->is_array() ? v->get_obj()
				: NULL;
}

bool role(const Account& u, const string& name)
{
	return contains(u.roles, "admin") || contains(u.roles, name);
}

bool in_scope(const Account& u, const string& lineage)
{
	if (u.groups == "*")
		return true;
	std::istringstream input(lineage);
	string name;
	while (std::getline(input, name, '/'))
		if (contains(u.groups, name))
			return true;
	return false;
}

bool allowed_node(const Account& u, const string& node)
{
	return u.nodes == "*" || contains(u.nodes, node);
}

bool service_action(const string& cmd)
{
	return contains("start,stop,restart,reload,kill,signal", cmd);
}

bool permitted(const Account& u, const string& cmd)
{
	if (cmd == "help_list" || cmd == "help_read")
		return u.roles != "config_agent";
	if (contains("list,stat,resource_list,resource_stat,catalog", cmd))
		return role(u, "viewer") || role(u, "monitor") ||
			role(u, "operator") || role(u, "resource_admin") ||
			role(u, "auditor");
	if (contains("resource_alerts,resource_history,resource_overrides",
		    cmd))
		return role(u, "monitor") || role(u, "operator") ||
			role(u, "resource_admin") || role(u, "auditor");
	if (contains("resource_audit,web_audit", cmd))
		return role(u, "auditor") && u.groups == "*";
	if (cmd == "metrics")
		return role(u, "monitor") && u.groups == "*";
	if (cmd == "master_config")
		return role(u, "admin") && u.groups == "*";
	if (contains("kill,signal", cmd))
		return role(u, "admin");
	if (service_action(cmd))
		return role(u, "operator");
	if (cmd == "resource_set" || cmd == "resource_reset")
		return role(u, "resource_admin");
	return false;
}

struct Call {
	string doc;
	string cmd, node, group, path, pid, mode, ttl, reason, signal;
	Strings limits;
	bool write() const
	{
		return service_action(cmd) || cmd == "resource_set" ||
			cmd == "resource_reset";
	}
	string target() const
	{
		if (!pid.empty())
			return "pid:" + pid;
		return path.empty() ? group : path;
	}
	bool parse_limits(json_node& input, int count)
	{
		if (count != 1 ||
			(!mode.empty() &&
				!contains("temporary,timed,permanent,all",
				mode)))
			return false;
		if (cmd == "resource_reset")
			return ttl.empty() && !input["limits"];
		if (mode == "all" ||
			(!ttl.empty() &&
				(ttl.size() > 8 ||
				ttl.find_first_not_of("0123456789") !=
				string::npos)))
			return false;
		json_node* obj =
			input["limits"] ? input["limits"]->get_obj() : NULL;
		if (!obj || !obj->is_object())
			return false;
		for (json_node* v = obj->first_child(); v;
			v = obj->next_child()) {
			if (!v->tag_name() ||
				(!v->is_number() && !v->is_string()) ||
				!v->get_text())
				return false;
			string k = v->tag_name(), s = v->get_text();
			static const char keys[] =
				"cpu_percent,cpu_period_us,cpu_burst_us,"
				"cpu_weight,memory_max,memory_high,"
				"memory_swap_max,"
				"memory_low,memory_min,memory_oom_group,"
				"tasks_max";
			if (!contains(keys, k) || s.empty() ||
				s.size() > 40 ||
				!limits.insert(std::make_pair(k, s)).second)
				return false;
		}
		return !limits.empty();
	}
	bool parse(json_node& input)
	{
		Names seen;
		for (json_node* v = input.first_child(); v;
			v = input.next_child()) {
			if (!v->tag_name() ||
				!seen.insert(v->tag_name()).second)
				return false;
			string k = v->tag_name();
			if (!contains("cmd,node,doc,path,group,pid,mode,ttl,"
				"reason,signum,limits",
				k))
				return false;
			if (k != "limits" &&
				(!v->get_text() ||
				(!v->is_string() && !v->is_number())))
				return false;
		}
		cmd = field(input, "cmd");
		node = field(input, "node");
		path = field(input, "path");
		group = field(input, "group");
		pid = field(input, "pid");
		mode = field(input, "mode");
		ttl = field(input, "ttl");
		reason = field(input, "reason");
		signal = field(input, "signum");
		if (!name_ok(cmd) || (cmd != "session" && !name_ok(node)))
			return false;
		if (cmd == "help_read" || cmd == "help_list") {
			doc = field(input, "doc");
			if (cmd == "help_list")
				return seen.size() == 2;
			return seen.size() == 3 && name_ok(doc);
		}
		if (seen.count("doc"))
			return false;
		if ((!path.empty() &&
			    (path[0] != '/' || path.size() > 4096)) ||
			(!group.empty() && !name_ok(group)) ||
			reason.size() > 200)
			return false;
		if (!pid.empty() &&
			(pid.size() > 10 || pid[0] == '0' ||
				pid.find_first_not_of("0123456789") !=
				string::npos ||
				atoll(pid.c_str()) > 2147483647))
			return false;
		int count = !path.empty() + !group.empty() + !pid.empty();
		if (count > 1 ||
			((service_action(cmd) || cmd == "stat") &&
				path.empty()))
			return false;
		if (cmd == "signal" && !contains("1,10,12,15", signal))
			return false;
		if (cmd == "resource_stat" && !count)
			return false;
		if (cmd == "resource_set" || cmd == "resource_reset") {
			return parse_limits(input, count);
		}
		return !input["limits"] && mode.empty() && ttl.empty();
	}

	string body(const Account& user) const
	{
		acl::json json;
		bool array = service_action(cmd) || cmd == "stat";
		json_node& data =
			array ? json.create_array() : json.create_node();
		json_node& item = array ? json.create_node() : data;
		if (!path.empty())
			item.add_text("path", path.c_str());
		if (!group.empty())
			item.add_text("group", group.c_str());
		if (!pid.empty())
			item.add_number("pid", atoll(pid.c_str()));
		if (array)
			data.add_child(item);
		if (cmd == "signal")
			json.get_root().add_number(
				"signum", atoi(signal.c_str()));
		if (!limits.empty()) {
			json_node& fields = json.create_node();
			for (const auto& kv : limits)
				fields.add_text(
				kv.first.c_str(), kv.second.c_str());
			data.add_child("limits", fields);
		}
		if (!mode.empty())
			data.add_text("mode", mode.c_str());
		if (!ttl.empty())
			data.add_number("ttl", atoll(ttl.c_str()));
		if (cmd == "resource_set" || cmd == "resource_reset")
			data.add_text("reason",
				("web/" + user.name + " " + reason).c_str());
		json.get_root()
			.add_text("cmd", cmd.c_str())
			.add_child("data", data);
		return json.get_root().to_string().c_str();
	}
};

int forward(const string& address, const string& cmd, const string& body,
	acl::string& out)
{
	acl::http_request http(address.c_str(), 4, 20);
	string url = cmd == "metrics" ? "/metrics" : "/?cmd=" + cmd;
	http.request_header()
		.set_url(url.c_str())
		.set_keep_alive(false)
		.set_content_type("text/json");
	if (!http.request(body.empty() ? NULL : body.data(), body.size()) ||
		!http.get_body(out))
		return 502;
	return http.http_status();
}

bool fetch(const string& addr, const string& cmd, acl::json& reply)
{
	acl::string body;
	if (forward(addr, cmd, "{\"cmd\":\"" + cmd + "\",\"data\":{}}",
		    body) != 200)
		return false;
	reply.update(body.c_str());
	return reply.finish() && rows(reply) &&
		field(reply.get_root(), "status") == "200";
}

// Only the node's own live inventory can establish worker or resource
// ownership.
struct Scope {
	Names targets;
	bool all;
	explicit Scope(bool unrestricted) : all(unrestricted) {}
	bool allows(const string& key) const
	{
		return all || targets.count(key);
	}
	bool populate(const string& address, const Account& u)
	{
		acl::json list;
		if (!fetch(address, "resource_list", list))
			return false;
		json_node* items = rows(list);
		for (json_node* v = items->first_child(); v;
			v = items->next_child()) {
			string lineage = field(*v, "group_path");
			if (!in_scope(u,
				lineage.empty() ? field(*v, "group")
				: lineage))
				continue;
			string kind = field(*v, "kind");
			if (kind == "worker")
				targets.insert("pid:" + field(*v, "pid"));
			else if (kind == "service")
				targets.insert(field(*v, "conf"));
			else if (kind == "group")
				targets.insert(field(*v, "group"));
		}
		return true;
	}
};

// An alias can point at the same master. Check its live worker list
// as well as the full config path, never just the displayed service name.
string console_path;

bool is_console(json_node& row)
{
	if (!console_path.empty() && field(row, "conf") != console_path)
		return false;
	json_node* procs = row["procs"] ? row["procs"]->get_obj() : NULL;
	if (!procs)
		return false;
	const string pid = std::to_string(getpid());
	for (json_node* p = procs->first_child(); p; p = procs->next_child()) {
		if (field(*p, "pid") == pid)
			return true;
	}
	return false;
}

bool registered(const string& address, const Call& call, bool& self)
{
	acl::json list;
	if (!fetch(address, "list", list))
		return false;
	json_node* items = rows(list);
	for (json_node* v = items->first_child(); v; v = items->next_child()) {
		if (field(*v, "conf") != call.path)
			continue;
		self = is_console(*v);
		return true;
	}
	return false;
}

string sanitize(acl::json& reply, const Account& u, const Call& call,
	const Scope& scope)
{
	json_node* items = rows(reply);
	if (!items)
		return "";
	string data = "[";
	for (json_node* v = items->first_child(); v;
		v = items->next_child()) {
		if (!v->first_child())
			continue;
		if (call.cmd == "list" || call.cmd == "stat") {
			if (!scope.allows(field(*v, "conf")))
				continue;
			if (is_console(*v))
				v->add_number("is_self", 1);
			if ((*v)["env"])
				(*v)["env"]->disable(true);
			if ((*v)["notify_recipients"])
				(*v)["notify_recipients"]->disable(true);
			if ((*v)["notify_addr"])
				(*v)["notify_addr"]->disable(true);
		} else if (call.cmd == "resource_overrides") {
			if (!scope.allows(field(*v, "target")))
				continue;
		} else if (!scope.all && !service_action(call.cmd)) {
			string group = field(*v, "group_path");
			if (!in_scope(u,
				group.empty() ? field(*v, "group")
				: group))
				continue;
		}
		if (data.size() > 1)
			data += ",";
		data += v->to_string().c_str();
	}
	return "{\"status\":200,\"msg\":\"ok\",\"data\":" + data + "]}";
}

bool audit(const Account& u, const Call& call, const char* peer, int status)
{
	string path = filename() + ".audit";
	int fd = open(path.c_str(),
		O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC |
			O_NONBLOCK,
		0600);
	if (fd < 0)
		return false;
	acl::json json;
	json.get_root()
		.add_number("timestamp", time(NULL))
		.add_text("user", u.name.c_str())
		.add_text("node", call.node.c_str())
		.add_text("action", call.cmd.c_str())
		.add_text("source", peer ? peer : "")
		.add_number("status", status)
		.add_text("target", call.target().c_str())
		.add_text("reason", call.reason.c_str());
	string line = json.get_root().to_string().c_str();
	line += "\n";
	bool ok = trusted(fd) &&
		write(fd, line.data(), line.size()) == (ssize_t)line.size();
	close(fd);
	return ok;
}

bool read_audit(HttpResponse& res, const string& node)
{
	string path = filename() + ".audit", data;
	int fd = open(
		path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0 && errno != ENOENT)
		return error(res, 500, "无法读取操作日志");
	if (fd >= 0) {
		FILE* fp = trusted(fd) ? fdopen(fd, "r") : NULL;
		if (!fp) {
			close(fd);
			return error(res, 500, "日志文件权限错误");
		}
		if (!fseek(fp, -524288, SEEK_END)) {
			int ch;
			while ((ch = fgetc(fp)) != EOF && ch != '\n') {
			}
		} else
			rewind(fp);
		char buf[8192];
		std::vector<string> entries;
		while (fgets(buf, sizeof(buf), fp)) {
			acl::json j;
			j.update(buf);
			if (j.finish() && field(j.get_root(), "node") == node)
				entries.push_back(
				j.get_root().to_string().c_str());
		}
		fclose(fp);
		for (size_t i = 0; i < entries.size() && i < 200; ++i) {
			if (i)
				data += ",";
			data += entries[entries.size() - 1 - i];
		}
	}
	return send(res, 200, "{\"status\":200,\"data\":[" + data + "]}");
}

#include "admin.h"
#include "releases.h"
#include "groups.h"
#include "help.h"

bool dispatch(HttpRequest& req, HttpResponse& res, Access& a, const Call& c)
{
	const Account& u = a.user;
	acl::json json;
	json_node& arr = json.create_array();
	if (c.cmd == "session") {
		for (const auto& node : a.nodes)
			if (allowed_node(u, node.first))
				arr.add_child(json.create_node().add_text(
				"id", node.first.c_str()));
		json.get_root()
			.add_number("status", 200)
			.add_text("name", u.name.c_str())
			.add_text("nodes", u.nodes.c_str())
			.add_text("roles", u.roles.c_str())
			.add_text("groups", u.groups.c_str())
			.add_child("data", arr);
		return send(res, 200, json.get_root().to_string().c_str());
	}
	auto deny = [&]() {
		audit(u, c, req.getRemoteAddr(), 403);
		return error(res, 403, "当前账号没有此操作权限");
	};
	if (!allowed_node(u, c.node) || !a.nodes.count(c.node) ||
		!permitted(u, c.cmd))
		return deny();
	if (c.cmd == "web_audit")
		return read_audit(res, c.node);
	if (c.cmd == "help_list" || c.cmd == "help_read")
		return manuals::serve(res, c.doc);
	const string& addr = a.nodes[c.node];
	Strings& catalog = a.catalog[c.node];
	if (contains("catalog,start", c.cmd) &&
		!groups::catalog(c.node, catalog))
		return error(res, 503, "无法核对服务的资源组");
	if (c.cmd == "catalog") {
		for (const auto& s : catalog) {
			if (!in_scope(u, s.second))
				continue;
			json_node& row = json.create_node();
			row.add_text("conf", s.first.c_str());
			row.add_text("group_path", s.second.c_str());
			arr.add_child(row);
		}
		json.get_root()
			.add_number("status", 200)
			.add_child("data", arr);
		return send(res, 200, json.get_root().to_string().c_str());
	}
	Scope scope(u.groups == "*");
	if (c.cmd == "start") {
		auto i = catalog.find(c.path);
		if (i == catalog.end() || !in_scope(u, i->second))
			return deny();
	} else {
		if (!scope.all && !scope.populate(addr, u))
			return error(res, 502, "无法验证资源归属");
		if (!c.target().empty() && !scope.allows(c.target()))
			return deny();
		bool self = false;
		if (service_action(c.cmd) && !registered(addr, c, self))
			return deny();
		if (self && contains("stop,kill,signal", c.cmd)) {
			audit(u, c, req.getRemoteAddr(), 403);
			return error(res, 403, "禁止停止当前管理控制台");
		}
	}
	if ((c.cmd == "resource_set" || c.cmd == "resource_reset") &&
		u.name.size() + c.reason.size() + 5 > 256)
		return error(res, 400, "账号及操作原因过长");
	if (c.write() && !audit(u, c, req.getRemoteAddr(), 102))
		return error(res, 500, "无法写入操作日志，已拒绝变更");
	acl::string body;
	int status = forward(
		addr, c.cmd, c.cmd == "metrics" ? "" : c.body(u), body);
	if (c.cmd == "metrics") {
		if (status != 200)
			return error(res, 502,
				"请检查节点连接及 resource_prometheus 配置");
		return send(
			res, 200, body.c_str(), "text/plain; charset=utf-8");
	}
	acl::json reply;
	reply.update(body.c_str());
	bool valid = reply.finish() && reply.get_root()["status"];
	if (!valid)
		status = 502;
	else if (status == 200)
		status = atoi(field(reply.get_root(), "status").c_str());
	if ((c.cmd == "resource_set" || c.cmd == "resource_reset") &&
		u.name.size() + c.reason.size() + 5 > 256)
		return error(res, 400, "账号及操作原因过长");
	if (c.write() && !audit(u, c, req.getRemoteAddr(), status))
		logger_error("cannot record action result");
	if (status != 200) {
		if (!valid)
			return error(res, 502,
				"节点不可达或响应无效，请刷新确认状态");
		return error(res,
			status >= 400 && status < 600 ? status : 502,
			field(reply.get_root(), "msg").c_str());
	}
	if (c.cmd == "master_config")
		return send(res, 200, body.c_str());
	string result = sanitize(reply, u, c, scope);
	if (result.empty())
		return error(res, 502, "节点返回的数据格式不正确");
	return send(res, 200, result);
}
} // namespace

void set_console_path(const char* path)
{
	console_path = path ? path : "";
}

void recover_releases()
{
	acl_fiber_create(releases::startup, NULL, 512 * 1024);
	acl_fiber_create(releases::maintenance, NULL, 512 * 1024);
}

bool console_api(HttpRequest& req, HttpResponse& res)
{
	const char* auth = req.getHeader("Authorization");
	Access access;
	if (!load(access,
		    auth && !strncmp(auth, "Bearer ", 7) ? auth + 7 : ""))
		return error(res, 503,
			"未配置访问文件或文件权限错误，请检查 "
			"web_access_file");
	if (access.user.name.empty())
		return error(res, 401, "访问令牌无效或已撤销");
	acl::string body;
	const bool global =
		(role(access.user, "admin") && access.user.nodes == "*" &&
			access.user.groups == "*") ||
		access.user.roles == "config_agent";
	if (!req.getBody(body, global ? 2 * 1024 * 1024 : 32768))
		return error(res, 400, "请求为空或过大");
	acl::json json;
	json.update(body.c_str());
	Call call;
	if (!json.finish())
		return error(res, 400, "无效的 JSON");
	if (contains(groups::commands, field(json.get_root(), "cmd")))
		return groups::handle(req, res, json.get_root(), auth + 7);
	if (contains(releases::commands, field(json.get_root(), "cmd")))
		return releases::handle(req, res, json.get_root(), auth + 7);
	if (contains(admin::commands, field(json.get_root(), "cmd")))
		return admin::handle(req, res, json.get_root(), auth + 7);
	if (body.size() > 32768 || !call.parse(json.get_root()))
		return error(res, 400, "无效的管理请求");
	return dispatch(req, res, access, call);
}

int create_access(const char* path, const char* endpoint)
{
	if (!*endpoint || strpbrk(endpoint, " \t\r\n"))
		return 1;
	string key = admin::random_key();
	if (key.empty())
		return 1;
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
	if (fd < 0) {
		perror(path);
		return 1;
	}
	string content = string("node local ") + endpoint +
		"\nuser admin admin * " + key + "\n";
	bool ok = write(fd, content.data(), content.size()) ==
		(ssize_t)content.size();
	if (close(fd) || !ok)
		return 1;
	printf("Created %s (0600). Use the 64-character token in the user "
	       "entry to sign in.\n",
		path);
	return 0;
}
