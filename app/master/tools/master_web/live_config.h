// A live edit uses the same registration, approval, validation, history
// and revision checks as the file editor. Only the supervisor writes.
int configure_service(Access& a, Call& c, json_node& input,
	const admin::Deployment& policy, string& msg)
{
	Strings files;
	const string& addr = a.nodes.at(c.node);
	msg = "仅可在线修改已加载且无需审批的本机服务";
	if (!admin::local_socket(addr) ||
		admin::config_map(a, c.node, files, policy) != 200 ||
		!files.count(c.path) ||
		!movable(policy, files, files.at(c.path)))
		return 403;
	Call target;
	target.path = files.at(c.path);
	bool self = false;
	if (!registered(addr, target, self) || self)
		return 403;
	Document doc;
	msg = "服务配置已变更，请刷新";
	if (!doc.read_file(target.path, false) ||
		doc.rev != field(input, "revision"))
		return 409;
	Strings args;
	args["path"] = target.path;
	args["revision"] = doc.rev;
	args["operator"] = a.user.name;
	Call request = c;
	acl::json out;
	if (input["content"]) {
		args["content"] = field(input, "content");
		request.cmd = "config_validate";
		int rc = admin::configs(a, request, input, out, policy, msg);
		if (rc != 200)
			return rc;
	}
	if (c.cmd == "resource_config_apply") {
		request.cmd = "config_backup";
		msg = "无法备份服务配置";
		int rc = admin::configs(a, request, input, out, policy, msg);
		if (rc != 200)
			return rc;
	}
	return online_call(addr, c.cmd, args, msg, &c.reason);
}

string quota_text(const Parameters& params)
{
	static const char* const keys[] = { "cpu_percent", "cpu_weight",
		"cpu_period_us", "cpu_burst_us", "tasks_max", "memory_max",
		"memory_high", "memory_swap_max", "memory_min", "memory_low",
		"memory_oom_group", "alert_cpu_percent", "alert_memory_percent",
		"alert_tasks_percent", "alert_oom" };
	string result;
	for (const char* prefix : {"master_", "master_worker_"}) {
		for (const char* key : keys) {
			string tag = string(prefix) + key;
			auto v = params.values.find(tag);
			if (v == params.values.end())
				continue;
			string val = v->second.substr(0, v->second.find('#'));
			result += tag + "=" + Parameters::trim(val) + "\n";
		}
	}
	return result;
}

