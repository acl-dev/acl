struct Baseline {
	Names pids;
	string events;
	bool started = false;
	long long exits = 0;

	string inspect(Item& it, json_node& r)
	{
		admin::Probe probe;
		if (field(r, "health_policy") != it.spec ||
			!probe.parse(it.spec))
			return "健康策略发生变化";
		Names now;
		std::istringstream ids(field(r, "workers"));
		string pid;
		while (std::getline(ids, pid, ','))
			if (!pid.empty())
				now.insert(pid);
		for (const auto& old : pids)
			if (!now.count(old))
				exits++;
		if (exits > probe.exits)
			return "worker 退出数量超限";
		string current = field(r, "oom_events");
		if (probe.oom &&
			(current.empty() || (started && current != events)))
			return "OOM 事件计数变化";
		started = true;
		pids.swap(now);
		events = current;
		return "";
	}
};

bool healthy(Plan& p, Access& a, Item& it, Baseline& baseline)
{
	acl::json result;
	int code = invoke(a, it, "config_health", result);
	string failure = code == 200
		? baseline.inspect(it, result.get_root())
		: (it.detail.empty() ? "无法完成健康检查" : it.detail);
	if (!failure.empty()) {
		p.failure = it.node + "/" + it.id + " " + failure;
		it.detail = failure;
		if (p.action == "rollback")
			rollback(p, a);
		else {
			p.state = "paused";
			p.save();
		}
		return false;
	}
	it.detail = "健康检查通过";
	return true;
}

// A resumed plan must pass a fresh observation before touching another
// target.
bool observe(Plan& p, Access& a, std::vector<Baseline>& samples, bool more)
{
	long long duration = p.observe + (more ? p.interval : 0);
	for (long long elapsed = 0; elapsed <= duration; elapsed++) {
		if (elapsed)
			acl::fiber::delay(1000);
		for (size_t i = 0; i < p.items.size(); ++i) {
			Item& it = p.items[i];
			if (it.state != "done")
				continue;
			if (!healthy(p, a, it, samples[i]))
				return false;
		}
	}
	return true;
}
