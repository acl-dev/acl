// Static checks for built-in ACL parameters. Application-specific keys are
// opaque.
struct Parameters {
	Strings values;
	std::map<string, size_t> lines;
	string issue;

	static string trim(const string& s)
	{
		size_t begin = s.find_first_not_of(" \r\t");
		return begin == string::npos
			? ""
			: s.substr(begin,
				s.find_last_not_of(" \r\t") - begin + 1);
	}
	static string lower(string s)
	{
		for (char& ch : s)
			ch = (char)tolower((unsigned char)ch);
		return s;
	}
	static bool integer(const string& s, long long min, long long max,
		long long& value)
	{
		size_t offset = min < 0 && !s.empty() &&
				(s.front() == '-' || s.front() == '+')
			? 1
			: 0;
		if (s.size() <= offset ||
			s.find_first_not_of("0123456789", offset) !=
				string::npos)
			return false;
		errno = 0;
		value = strtoll(s.c_str(), NULL, 10);
		return !errno && value >= min && value <= max;
	}
	bool fail(const string& key, const string& message)
	{
		std::ostringstream out;
		if (lines.count(key))
			out << "第 " << lines[key] << " 行 ";
		issue = out.str() + key + " " + message;
		return false;
	}
	bool range(const string& k, long long lo, long long hi, long long& v)
	{
		if (!values.count(k) || integer(values[k], lo, hi, v))
			return true;
		std::ostringstream text;
		text << "必须是 " << lo << " 到 " << hi << " 的整数";
		return fail(k, text.str());
	}
	bool choices(const string& k, const string& valid)
	{
		return !values.count(k) ||
			contains(valid, lower(values[k])) ||
			fail(k, "可选值为 " + valid);
	}
	bool memory(const string& key, bool maximum, long long& n)
	{
		string s = lower(values[key]);
		size_t pos = s.find_first_not_of("0123456789");
		string unit = pos == string::npos ? "" : s.substr(pos);
		int shift = 0;
		if (!unit.empty()) {
			if (!contains("k,m,g,kib,mib,gib", unit))
				return fail(key,
				"单位应为字节、K、M、G、"
				"KiB、MiB 或 GiB");
			shift = unit[0] == 'k'	 ? 10
				: unit[0] == 'm' ? 20
				: 30;
		}
		if (!integer(s.substr(0, pos), maximum ? 1 : 0,
			    LLONG_MAX >> shift, n))
			return fail(key, "内存额度无效");
		n <<= shift;
		return true;
	}
	bool quota(const string& p)
	{
		long long period = 100000, burst = 0, n = 0, high = 0,
			  limit = LLONG_MAX;
		if (!range(p + "cpu_period_us", 1000, 1000000, period) ||
			!range(p + "cpu_burst_us", 0, LLONG_MAX, burst) ||
			!range(p + "cpu_weight", 1, 10000, n) ||
			!range(p + "tasks_max", 1, INT_MAX, n) ||
			!choices(p + "memory_oom_group", "yes,no") ||
			!choices(p + "alert_oom", "yes,no"))
			return false;
		string key = p + "cpu_percent";
		if (values.count(key)) {
			string s = values[key];
			size_t dot = s.find('.');
			long long whole = 0, fraction = 0;
			if (!integer(s.substr(0, dot), 0, INT_MAX, whole) ||
				(dot != string::npos &&
				(s.size() - dot > 3 ||
				!integer(s.substr(dot + 1), 0,
				99, fraction))))
				return fail(key, "应为正数，最多两位小数");
			if (dot != string::npos && dot + 2 == s.size())
				fraction *= 10;
			long long micros =
				(whole * 100 + fraction) * period / 10000;
			if (micros < 1000 || burst > micros)
				return fail(key,
				"周期内配额须至少 1000 "
				"微秒且不小于突发额度");
		} else if (values.count(p + "cpu_period_us") ||
			values.count(p + "cpu_burst_us"))
			return fail(
				key, "设置周期或突发额度时必须指定 CPU 上限");
		for (const char* suffix :
			{"max", "high", "swap_max", "low", "min"}) {
			key = p + "memory_" + suffix;
			if (!values.count(key))
				continue;
			if (!memory(key, key == p + "memory_max", n))
				return false;
			if (key == p + "memory_max")
				limit = n;
			if (key == p + "memory_high")
				high = n;
		}
		if (high > limit)
			return fail(
				p + "memory_high", "不能超过同层内存上限");
		for (const char* metric : {"cpu", "memory", "tasks"}) {
			key = p + "alert_" + metric + "_percent";
			if (!values.count(key))
				continue;
			if (!range(key, 0, 100, n))
				return false;
			string required = p + metric +
				(string(metric) == "cpu" ? "_percent"
				: "_max");
			if (n && !values.count(required))
				return fail(key, "需要同层的 " + required);
		}
		return true;
	}
	static bool unique_key(const string& key)
	{
		return key.find("master_worker_") == 0 ||
			key.find("master_cpu_") == 0 ||
			key.find("master_memory_") == 0 ||
			key.find("master_alert_") == 0 ||
			key == "master_tasks_max" ||
			key == "master_resource_group" ||
			key == "master_command" || key == "oom_score_adj" ||
			key == "master_oom_score_adj" ||
			key == "resource_group";
	}
	bool master_settings()
	{
		long long n = 0;
		if (!values.count("manage_addr") &&
			!values.count("service_directory"))
			return true;
		const char* keys[] = {
			"default_process_limit", "service_throttle_time",
			"rw_timeout", "reload_timeout", "start_timeout",
			"event_delay_sec", "event_delay_usec", "buf_size"
		};
		for (const char* key : keys) {
			if (!range(key, 0, INT_MAX, n))
				return false;
		}
		return true;
	}
	bool worker_scope()
	{
		if (!values.count("master_resource_scope") ||
			lower(values["master_resource_scope"]) != "process")
			return true;
		for (const auto& v : values) {
			if (v.first.find("master_worker_") == 0)
				return fail(v.first,
				"不能与 process 范围同时使用");
		}
		return true;
	}
	bool parse(const string& text)
	{
		std::istringstream input(text);
		string line;
		size_t num = 0;
		while (std::getline(input, line)) {
			num++;
			line = trim(line);
			size_t eq = line.find('=');
			if (!eq || eq == string::npos || line[0] == '#')
				continue;
			string key = lower(trim(line.substr(0, eq))),
			       v = trim(line.substr(eq + 1));
			if (!name_ok(key))
				continue;
			if (values.count(key) && unique_key(key))
				return fail(key, "重复配置");
			values[key] = v;
			lines[key] = num;
		}
		long long max = 0, prefork = 0, n = 0;
		if (!range("master_maxproc", 0, INT_MAX, max) ||
			!range("master_prefork", 0, INT_MAX, prefork) ||
			!range("oom_score_adj", -1000, 1000, n) ||
			!range("master_oom_score_adj", -1000, 1000, n) ||
			!range("resource_history_limit", 1, 10000, n) ||
			!range("resource_orphan_timeout", 0, 86400, n) ||
			!range("resource_cleanup_interval", 0, 86400, n) ||
			!choices("master_parent_death_signal",
				"term,kill,none") ||
			!choices("resource_orphan_policy",
				"ignore,refuse,kill,terminate") ||
			!choices(
				"master_resource_scope", "service,process") ||
			!choices("master_type",
				"inet,unix,sock,udp,fifo,none"))
			return false;
		if (values.count("master_type") ||
			values.count("master_command")) {
			if (values["master_type"].empty())
				return fail("master_type", "缺少服务类型");
			if (values["master_command"].empty())
				return fail("master_command", "缺少服务程序");
			if (lower(values["master_type"]) != "none" &&
				values["master_service"].empty())
				return fail(
				"master_service", "缺少服务监听地址");
		}
		if (!master_settings())
			return false;
		if (values.count("resource_history_ttl")) {
			string s = values["resource_history_ttl"];
			size_t pos = s.find_first_not_of("0123456789");
			string u = pos == string::npos ? "" : s.substr(pos);
			int factor = u == "d" ? 86400
				: u == "h"    ? 3600
				: u == "m"    ? 60
				: 1;
			if ((!u.empty() && !contains("s,m,h,d", u)) ||
				!integer(s.substr(0, pos), 0,
				INT_MAX / factor, n))
				return fail("resource_history_ttl",
				"应为秒数或带 s、m、h、d 的时长");
		}
		if (max && prefork > max)
			return fail(
				"master_prefork", "不能大于 master_maxproc");
		if (values.count("master_oom_score_adj") &&
			values.count("oom_score_adj"))
			return fail(
				"oom_score_adj", "不能同时设置两个 OOM 分数");
		for (const char* key : {"master_resource_group",
			     "resource_group", "resource_parent"})
			if (values.count(key) &&
				(!name_ok(values[key]) ||
				values[key][0] == '.'))
				return fail(key, "资源组名称不合法");
		if (values.count("resource_parent") &&
			values["resource_parent"] == values["resource_group"])
			return fail("resource_parent", "不能指向当前组");
		if (!worker_scope())
			return false;
		return quota("master_") && quota("master_worker_") &&
			quota("resource_");
	}
};
