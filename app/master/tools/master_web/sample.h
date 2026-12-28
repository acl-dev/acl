int sample(const string& addr, const string& path, bool service,
	const string& spec, acl::json& out, string& message)
{
	Probe probe;
	if (!probe.parse(spec))
		return 500;
	auto fail = [&](const string& why) {
		message = why;
		return 424;
	};
	if (service) {
		Service now;
		if (!now.read(addr, path) ||
			now.pids.size() < (size_t)now.prefork)
			return fail("服务不可用或 worker 数量不足");
		string ids;
		for (const auto& pid : now.pids)
			ids += pid + ",";
		out.get_root().add_text("workers", ids.c_str());
	} else if (probe.address.empty())
		return fail("自定义发布必须配置业务探测");
	if (!probe.ping())
		return fail(probe.url.empty() ? "TCP 连接失败"
				: "HTTP 健康检查失败");
	if (!probe.cpu && !probe.memory && !probe.oom)
		return 200;
	Call c;
	c.cmd = "resource_stat";
	c.path = path;
	acl::string reply;
	acl::json doc;
	if (forward(addr, c.cmd, c.body(Account()), reply) != 200)
		return fail("无法读取资源统计");
	doc.update(reply.c_str());
	if (!doc.finish() || !rows(doc))
		return fail("资源统计无效");
	json_node* list = rows(doc);
	for (json_node* r = list->first_child(); r; r = list->next_child()) {
		if (field(*r, "kind") != "service")
			continue;
		auto value = [&](const char* key) {
			string s = field(*r, key);
			char* end = NULL;
			double n = strtod(s.c_str(), &end);
			return !s.empty() && !*end && n >= 0 ? n : -1.;
		};
		if (probe.cpu) {
			double used = value("cpu_usage_percent"),
			       limit = value("cpu_limit_percent");
			if (used < 0 || limit <= 0)
				return fail("CPU 采样或限额不可用");
			if (used * 100 >= limit * probe.cpu)
				return fail("CPU 使用率达到阈值");
		}
		if (probe.memory) {
			double used = value("memory_usage_percent");
			if (used < 0)
				return fail("内存采样或限额不可用");
			if (used >= probe.memory)
				return fail("内存使用率达到阈值");
		}
		if (probe.oom) {
			if (value("oom") < 0 || value("oom_kill") < 0)
				return fail("OOM 计数不可用");
			out.get_root().add_text("oom_events",
				(field(*r, "oom") + "/" +
				field(*r, "oom_kill"))
				.c_str());
		}
		return 200;
	}
	return fail("未找到服务资源统计");
}
