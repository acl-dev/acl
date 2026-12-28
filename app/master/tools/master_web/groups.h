
namespace groups
{
const char* const commands =
	"group_list,group_create,group_update,group_delete,group_apply,"
	"group_live_create,group_live_update,group_live_delete,"
	"group_move_check,group_service_move,group_tree_move,group_tree_check,"
	"group_batch_move,group_batch_check,"
	"resource_config_check,resource_config_apply";

// Only the local supervisor owning the configured Unix socket can reload.
// Neither a PID nor a command line is accepted from the client.
pid_t supervisor(const string& addr)
{
#ifdef __linux__
	sockaddr_un sa = {};
	sa.sun_family = AF_UNIX;
	if (addr.empty() || addr[0] != '/' ||
		addr.size() >= sizeof(sa.sun_path))
		return -1;
	memcpy(sa.sun_path, addr.c_str(), addr.size() + 1);
	int flags = SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK;
	admin::Descriptor fd(socket(AF_UNIX, flags, 0));
	if (fd.fd < 0 || connect(fd.fd, (sockaddr*) &sa, sizeof(sa)))
		return -1;
	struct ucred peer;
	socklen_t len = sizeof(peer);
	if (getsockopt(fd.fd, SOL_SOCKET, SO_PEERCRED, &peer, &len))
		return -1;
	if (peer.pid > 1 && peer.pid == getppid())
		return peer.pid;
#else
	(void) addr;
#endif
	return -1;
}

bool references(const string& path, const string& id)
{
	Document doc;
	if (!doc.read_file(path, false))
		return true;
	std::istringstream lines(doc.text);
	string line;
	while (std::getline(lines, line)) {
		size_t eq = line.find('=');
		if (eq == string::npos)
			continue;
		string key = Parameters::trim(line.substr(0, eq));
		if (Parameters::lower(key) != "master_resource_group")
			continue;
		std::istringstream value(line.substr(eq + 1));
		string name;
		if (!(value >> name) || name == id)
			return true;
	}
	return false;
}

bool unused(const string& addr, const string& id, Names& paths)
{
	acl::json list, overrides;
	if (!fetch(addr, "resource_list", list) ||
		!fetch(addr, "resource_overrides", overrides))
		return false;
	json_node* items = rows(overrides);
	for (auto* v = items->first_child(); v; v = items->next_child())
		if (field(*v, "target") == id)
			return false;
	items = rows(list);
	for (auto* v = items->first_child(); v; v = items->next_child()) {
		if (field(*v, "kind") != "service")
			continue;
		if (field(*v, "group") == id)
			return false;
		paths.insert(field(*v, "conf"));
	}
	for (const string& path : paths)
		if (references(path, id))
			return false;
	return true;
}

int online_call(const string& addr, const string& cmd,
	const Strings& args, string& msg, string* tx = nullptr)
{
	acl::json body, reply;
	json_node& params = body.create_node();
	for (const auto& kv : args)
		params.add_text(kv.first.c_str(), kv.second.c_str());
	body.get_root().add_text("cmd", cmd.c_str()).add_child("data", params);
	acl::string result;
	int rc = forward(addr, cmd, body.get_root().to_string().c_str(),
		result);
	msg = "未收到有效响应，请刷新核实配置和进程归属";
	reply.update(result.c_str());
	if (!reply.finish() || field(reply.get_root(), "status") !=
			std::to_string(rc))
		return 502;
	msg = field(reply.get_root(), "msg");
	if (tx) {
		*tx = field(reply.get_root(), "transaction");
		if (rc != 200 && !tx->empty())
			msg += " · " + *tx;
	}
	return rc;
}

#include "group_moves.h"

int move_service(Access& a, const Call& c, json_node& input,
	const admin::Deployment& policy, const Store& store, string& msg)
{
	Strings files;
	const string& addr = a.nodes.at(c.node);
	msg = "仅可迁移已加载且无需审批或自定义发布的本机服务";
	if (admin::config_map(a, c.node, files, policy) != 200 ||
		!files.count(c.path) ||
		!movable(policy, files, files.at(c.path)))
		return 403;
	Call target;
	target.path = files.at(c.path);
	bool self = false;
	if (!registered(addr, target, self) || self)
		return 403;
	string id = field(input, "group");
	if (id != "-" && !store.entries.count(id)) {
		msg = "目标组不存在";
		return 400;
	}
	Document doc;
	msg = "服务配置已变更，请刷新";
	if (!doc.read_file(target.path, false) ||
		doc.rev != field(input, "revision"))
		return 409;
	Strings args;
	args["path"] = target.path;
	args["group"] = id;
	args["revision"] = doc.rev;
	if (c.cmd == "group_move_check")
		return online_call(addr, "resource_migrate_check", args, msg);
	Call backup = c;
	backup.cmd = "config_backup";
	acl::json out;
	msg = "无法备份服务配置";
	int rc = admin::configs(a, backup, input, out, policy, msg);
	if (rc != 200)
		return rc;
	return online_call(addr, "resource_service_move", args, msg);
}

int mutate(Store& store, Access& a, const Call& c, json_node& input,
	const admin::Deployment& policy, string& msg)
{
	const string& id = c.path;
	bool live = c.cmd.find("group_live_") == 0;
	bool create = c.cmd == "group_create" || c.cmd == "group_live_create";
	bool remove = c.cmd == "group_delete" || c.cmd == "group_live_delete";
	bool exists = store.entries.count(id);
	msg = "组名已存在、版本已变化或文件冲突，请刷新";
	if (create == exists)
		return 409;
	Group old;
	if (exists) {
		old = store.entries.at(id);
		if (field(input, "revision") != old.doc.rev)
			return 409;
	}
	Strings files;
	if (admin::config_map(a, c.node, files, policy) != 200)
		return 500;
	string path = exists ? old.doc.path : store.dir + "/" + id + ".cf";
	Strings args;
	args["group"] = id;
	args["file"] = path;
	if (exists)
		args["revision"] = old.doc.rev;
	const string& addr = a.nodes.at(c.node);
	Names paths;
	for (const auto& kv : files) {
		if (kv.second == path) {
			msg = "该组已单独登记，请使用原配置发布流程";
			return 403;
		}
		paths.insert(kv.second);
	}
	if (remove) {
		for (const auto& kv : a.catalog[c.node])
			paths.insert(kv.first);
		store.entries.erase(id);
		if (!store.tree(msg))
			return 409;
		if (!unused(a.nodes.at(c.node), id, paths)) {
			msg = "存在服务引用、额度覆盖或无法核实引用";
			return 409;
		}
	} else {
		Group g;
		g.doc.text = field(input, "content");
		msg = "请检查组名及资源参数";
		if (!g.parse(msg) || g.id != id)
			return 400;
		store.entries[id] = g;
		if (!store.tree(msg))
			return 400;
		args["content"] = g.doc.text;
		if (create && live)
			return online_call(addr, "resource_group_create",
				args, msg);
		if (create)
			return store.create(g);
	}
	string backup = admin::releases_dir() + "/group-backups";
	string version;
	if (!admin::private_folder(admin::releases_dir()) ||
		!admin::private_folder(backup) ||
		admin::snapshot(backup, old.doc, a.user.name,
			c.cmd, version) != 200) {
		msg = "无法备份资源组";
		return 500;
	}
	if (live)
		return online_call(addr, remove ? "resource_group_delete"
			: "resource_group_update", args, msg);
	msg = "文件已变化或写入失败，请刷新";
	if (!remove)
		return admin::replace_file(old.doc, field(input, "content"));
	struct stat st;
	if (lstat(path.c_str(), &st) || admin::revision(st) != old.doc.rev)
		return 409;
	return !unlink(path.c_str()) && admin::sync_dir(store.dir) ? 200 : 500;
}

// A stopped service may have changed groups since the access file
// was written. Never authorize a scoped start from an obsolete lineage.
bool catalog(const string& node, Strings& paths)
{
	admin::Deployment policy;
	if (!policy.load_policy(node))
		return false;
	if (policy.group_dir.empty() || !policy.endpoint.empty())
		return true;
	Store store;
	string why;
	if (!store.load_dir(policy.group_dir, why))
		return false;
	for (auto& kv : paths) {
		Document doc;
		Parameters params;
		kv.second.clear();
		if (!doc.read_file(kv.first, false) || !params.parse(doc.text))
			continue;
		string id = params.values["master_resource_group"];
		if (store.entries.count(id))
			kv.second = store.entries.at(id).lineage;
		else if (id.empty())
			kv.second = "-";
	}
	return true;
}

bool handle(HttpRequest& req, HttpResponse& res, json_node& input,
	const string& token)
{
	Call c;
	c.cmd = field(input, "cmd");
	c.node = field(input, "node");
	c.path = field(input, "id");
	bool list = c.cmd == "group_list", apply = c.cmd == "group_apply";
	if (!name_ok(c.node) || (!list && !apply && !valid_id(c.path)))
		return error(res, 400, "资源组名称无效");
	admin::Descriptor lock(open((filename() + ".lock").c_str(),
		O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
	if (!trusted(lock.fd) || flock(lock.fd, LOCK_EX | LOCK_NB))
		return error(res, 409, "另一项变更正在执行");
	Access a;
	if (!load(a, token) || a.user.name.empty() ||
		!releases::admin_user(a.user) || !a.nodes.count(c.node) ||
		req.getHeader("X-Master-Web-Peer")) {
		audit(a.user, c, req.getRemoteAddr(), 403);
		return error(res, 403, "需要全局管理员权限");
	}
	bool config = c.cmd == "resource_config_check" ||
		c.cmd == "resource_config_apply";
	admin::Deployment policy;
	if (!policy.load_policy(c.node) || !policy.endpoint.empty() ||
		(!config && !list && policy.group_dir.empty()))
		return error(res, 403, "请在本机 .deploy 配置 groups 目录");
	Store store;
	string msg = "请检查资源组目录、文件权限和内容";
	if (!config && !policy.group_dir.empty() &&
		!store.load_dir(policy.group_dir, msg))
		return error(res, 422, msg.c_str());
	acl::json out;
	json_node& root = out.get_root();
	if (list) {
		if (policy.group_dir.empty())
			root.add_number("no_directory", 1);
		store.render(out);
		acl::json state;
		const string& addr = a.nodes.at(c.node);
		if (fetch(addr, "resource_list", state)) {
			auto& info = state.get_root();
			bool online = supervisor(addr) > 1 &&
				field(info, "online_groups") == "1";
			bool supported = admin::local_socket(addr) &&
				field(info, "live_config") == "1";
			if (supported)
				root.add_number("live_config", 1);
			if (online)
				root.add_number("online", 1);
			if (field(info, "batch_moves") == "1")
				root.add_number("batch", 1);
			memberships(out, a, c.node, policy, state,
				online || supported);
		}
		root.add_number("status", 200);
		return send(res, 200, root.to_string().c_str());
	}
	if (admin::has_pending() ||
		!audit(a.user, c, req.getRemoteAddr(), 102))
		return error(res, 503, "存在未恢复事务或审计不可用");
	int status;
	bool move = c.cmd == "group_service_move" ||
		c.cmd == "group_move_check";
	bool batch = c.cmd.find("group_tree_") == 0 ||
		c.cmd.find("group_batch_") == 0;
	bool live = batch || move || c.cmd.find("group_live_") == 0;
	if (config) {
		status = configure_service(a, c, input, policy, msg);
	} else if (live && supervisor(a.nodes.at(c.node)) < 1) {
		msg = "无法核实本机管理套接字";
		status = 403;
	} else if (batch) {
		MovePlan plan;
		status = plan.run(a, c, input, policy, store, msg);
	} else if (move) {
		status = move_service(a, c, input, policy, store, msg);
	} else if (apply) {
		pid_t pid = supervisor(a.nodes.at(c.node));
		status = pid > 1 && pid == getppid() &&
			!kill(pid, SIGHUP) ? 200 : 503;
		msg = "仅可重载通过本机管理套接字核实的父进程";
	} else {
		status = mutate(store, a, c, input, policy, msg);
	}
	audit(a.user, c, req.getRemoteAddr(), status);
	if (status != 200)
		return error(res, status, msg.c_str());
	if (config) {
		const char* tip = c.cmd == "resource_config_check"
			? "预检查通过" : "已保存并立即生效，已有额度策略仍优先";
		root.add_number("status", 200).add_text("msg", tip)
			.add_text("transaction", c.reason.c_str());
		return send(res, 200, root.to_string().c_str());
	}
	if (batch) {
		string result = c.cmd.find("_check") != string::npos
			? "预检查通过" : "已迁移并保存";
		result += " · " + c.reason;
		root.add_number("status", 200).add_text("msg", result.c_str())
			.add_text("transaction", c.reason.c_str());
		return send(res, 200, root.to_string().c_str());
	}
	if (live) {
		root.add_number("status", 200).add_text("msg",
			c.cmd == "group_move_check" ? "迁移预检查通过" :
			"已在线生效并保存");
		return send(res, 200, root.to_string().c_str());
	}
	root.add_number("status", 200)
		.add_text("msg", apply ? "已请求重载，请核对运行状态" :
			"资源组已保存，请重载实例使配置生效");
	return send(res, 200, root.to_string().c_str());
}
} // namespace groups
