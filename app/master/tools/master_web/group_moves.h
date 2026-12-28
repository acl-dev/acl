// Moving a registered service only patches master_resource_group.
// Respect approval and custom deployment rules even for aliased paths.
bool movable(const admin::Deployment& policy, const Strings& files,
	const string& path)
{
	if (path.empty() || path == console_path)
		return false;
	bool found = false;
	for (const auto& item : files) {
		if (item.second != path)
			continue;
		if (policy.mode(item.first) == 2 ||
			policy.review.count(item.first))
			return false;
		found = true;
	}
	return found;
}

#include "live_config.h"

// Keep the original group_list data array intact for older clients.
void memberships(acl::json& out, const Access& a, const string& node,
	const admin::Deployment& policy, acl::json& state, bool online)
{
	Strings files, active, base;
	if (admin::config_map(a, node, files, policy) != 200)
		return;
	json_node* list = rows(state);
	for (auto* v = list->first_child(); v; v = list->next_child())
		if (field(*v, "kind") == "service") {
			active[field(*v, "conf")] = field(*v, "group");
			base[field(*v, "conf")] = field(*v, "base_fields");
		}

	json_node& members = out.create_array();
	for (const auto& file : files) {
		const string& path = file.second;
		if (!active.count(path))
			continue;
		Document doc;
		Parameters values;
		if (!doc.read_file(path, false) || !values.parse(doc.text))
			continue;
		string id = values.values["master_resource_group"];
		bool can = online && movable(policy, files, path);
		string scope = values.values["master_resource_scope"];
		bool process = Parameters::lower(scope) == "process";
		string disk = quota_text(values);
		Parameters loaded;
		loaded.parse(base[path]);
		bool pending = disk != quota_text(loaded);
		json_node& row = out.create_node();
		row.add_text("id", file.first.c_str())
			.add_text("path", path.c_str())
			.add_text("revision", doc.rev.c_str())
			.add_text("configured_group", id.c_str())
			.add_number("process_scope", process ? 1 : 0)
			.add_text("quota_fields", disk.c_str())
			.add_number("quota_pending", pending ? 1 : 0)
			.add_text("active_group", active[path].c_str())
			.add_number("pending", id != active[path] ? 1 : 0)
			.add_number("can_move", can ? 1 : 0);
		members.add_child(row);
	}
	out.get_root().add_child("members", members);
}

struct MovePlan {
	Strings args, files;
	Names selected;
	bool check;
	string addr, cmd;

	int member(Access& a, const Call& c, const admin::Deployment& p,
		const string& item, string& msg)
	{
		size_t sep = item.find(':');
		string id = item.substr(0, sep);
		msg = "服务不可迁移或重复选择";
		if (sep == string::npos || !files.count(id) ||
			!movable(p, files, files.at(id)) ||
			!selected.insert(id).second)
			return 403;
		Call target;
		target.path = files.at(id);
		bool self = false;
		if (!registered(addr, target, self) || self)
			return 403;
		Document doc;
		msg = "服务配置已变化，请重新预检查";
		if (!doc.read_file(target.path, false) ||
			doc.rev != item.substr(sep + 1))
			return 409;
		string n = std::to_string(selected.size() - 1);
		args["path" + n] = target.path;
		args["revision" + n] = doc.rev;
		if (check)
			return 200;
		Call backup = c;
		backup.cmd = "config_backup";
		backup.path = id;
		acl::json input, out;
		input.get_root().add_text("revision", doc.rev.c_str());
		msg = "服务配置备份失败";
		return admin::configs(a, backup, input.get_root(), out, p, msg);
	}

	int services(Access& a, const Call& c, json_node& input,
		const admin::Deployment& p, const Store& store, string& msg)
	{
		cmd = "resource_service_batch";
		if (c.path != "-" && !store.entries.count(c.path))
			return 400;
		std::istringstream items(field(input, "members"));
		string item;
		while (std::getline(items, item, ',')) {
			if (selected.size() >= 32)
				return 400;
			int rc = member(a, c, p, item, msg);
			if (rc != 200)
				return rc;
		}
		return selected.empty() ? 400 : 200;
	}

	int tree(Access& a, const Call& c, json_node& input,
		const admin::Deployment& p, const Store& store, string& msg)
	{
		cmd = "resource_group_move";
		string parent = field(input, "parent");
		msg = "资源组不存在或版本已变化";
		if (!store.entries.count(c.path) ||
			(parent != "-" && !store.entries.count(parent)))
			return 400;
		const Group& g = store.entries.at(c.path);
		if (field(input, "revision") != g.doc.rev)
			return 409;
		msg = "不能迁移控制台或绕过已登记的发布策略";
		for (const auto& kv : files)
			if (kv.second == g.doc.path)
				return 403;
		acl::json state;
		if (!fetch(addr, "resource_list", state))
			return 502;
		json_node* list = rows(state);
		for (auto* v = list->first_child(); v; v = list->next_child()) {
			string path = field(*v, "group_path") + "/";
			if (field(*v, "kind") != "service" ||
				path.find(g.lineage + "/") != 0)
				continue;
			Call target;
			target.path = field(*v, "conf");
			bool self = false;
			if (!registered(addr, target, self) || self ||
				!movable(p, files, target.path))
				return 403;
		}
		args["parent"] = parent;
		args["revision"] = g.doc.rev;
		if (check)
			return 200;
		string dir = admin::releases_dir() + "/group-backups";
		string version;
		msg = "资源组备份失败";
		if (!admin::private_folder(admin::releases_dir()) ||
			!admin::private_folder(dir))
			return 500;
		return admin::snapshot(dir, g.doc, a.user.name, c.cmd, version);
	}

	int run(Access& a, Call& c, json_node& input,
		const admin::Deployment& p, const Store& store, string& msg)
	{
		check = c.cmd == "group_tree_check" ||
			c.cmd == "group_batch_check";
		addr = a.nodes.at(c.node);
		if (admin::config_map(a, c.node, files, p) != 200)
			return 500;
		args["operator"] = a.user.name;
		args["group"] = c.path;
		if (check)
			args["check"] = "1";
		int rc = c.cmd.find("group_tree_") == 0
			? tree(a, c, input, p, store, msg)
			: services(a, c, input, p, store, msg);
		if (rc != 200)
			return rc;
		return online_call(addr, cmd, args, msg, &c.reason);
	}
};
