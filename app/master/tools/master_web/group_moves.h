// All service identifiers come from the node's publish allowlist.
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
		msg = "只允许直接发布的服务，不允许重复或迁移控制台";
		if (sep == string::npos || !files.count(id) ||
			p.mode(id) != 1 || p.review.count(id) ||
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
				!allowed(p, target.path))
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

	bool allowed(const admin::Deployment& p, const string& path)
	{
		for (const auto& kv : files) {
			if (kv.second != path)
				continue;
			return p.mode(kv.first) == 1 &&
				!p.review.count(kv.first);
		}
		return false;
	}

	int run(Access& a, Call& c, json_node& input,
		const admin::Deployment& p, const Store& store, string& msg)
	{
		check = c.cmd == "group_tree_check" ||
			c.cmd == "group_batch_check";
		addr = a.nodes.at(c.node);
		if (admin::config_map(c.node, files) != 200)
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
