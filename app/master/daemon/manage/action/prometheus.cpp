#include "stdafx.h"
#include "master/master_stats.h"
#include <map>
#include <string>

namespace
{
using std::string;

struct Metric {
	const char *key, *name, *help;
	double divisor;
};

// Keep Prometheus units independent of the JSON management protocol.
const Metric metrics[] = {
	{ "services", "services",
		"Registered services in a resource group and its descendants.",
		1 },
	{ "direct_services", "direct_services",
		"Registered services directly assigned to a group.", 1 },
	{ "proc_total", "workers", "Workers managed directly by acl_master.",
		1 },
	{ "cpu_usage_percent", "cpu_usage_cores",
		"CPU cores used during the last sample interval.", 100 },
	{ "cpu_limit_percent", "cpu_limit_cores",
		"Finite CPU quota in logical cores.", 100 },
	{ "cpu_throttled_percent", "cpu_throttled_ratio",
		"Fraction of sampled periods with throttling.", 100 },
	{ "cpu_usage_usec", "cpu_usage_seconds_total", "Total CPU time.", 1e6 },
	{ "cpu_user_usec", "cpu_user_seconds_total", "CPU time in user mode.",
		1e6 },
	{ "cpu_system_usec", "cpu_system_seconds_total",
		"CPU time in kernel mode.", 1e6 },
	{ "cpu_periods", "cpu_periods_total", "Elapsed CPU scheduling periods.",
		1 },
	{ "cpu_throttled_count", "cpu_throttled_periods_total",
		"CPU scheduling periods with throttling.", 1 },
	{ "cpu_throttled_usec", "cpu_throttled_seconds_total",
		"Time spent throttled.", 1e6 },
	{ "memory_current", "memory_usage_bytes", "Current memory usage.", 1 },
	{ "memory_max", "memory_limit_bytes", "Finite memory hard limit.", 1 },
	{ "memory_high", "memory_high_bytes",
		"Finite memory reclaim threshold.", 1 },
	{ "memory_peak", "memory_peak_bytes", "Peak memory usage.", 1 },
	{ "memory_usage_percent", "memory_usage_ratio",
		"Fraction of the local memory hard limit in use.", 100 },
	{ "memory_swap_current", "swap_usage_bytes", "Current swap usage.", 1 },
	{ "memory_swap_max", "swap_limit_bytes", "Finite swap limit.", 1 },
	{ "memory_high_events", "memory_high_events_total",
		"Memory high threshold events.", 1 },
	{ "memory_max_events", "memory_limit_events_total",
		"Memory hard limit events.", 1 },
	{ "oom", "oom_events_total", "OOM events from memory.events.", 1 },
	{ "oom_kill", "oom_kills_total", "OOM kills from memory.events.", 1 },
	{ "oom_group_kill", "oom_group_kills_total",
		"Whole group OOM kills from memory.events.", 1 },
	{ "local_oom", "local_oom_events_total",
		"OOM events triggered at this level.", 1 },
	{ "local_oom_kill", "local_oom_kills_total", "OOM kills at this level.",
		1 },
	{ "local_oom_group_kill", "local_oom_group_kills_total",
		"Whole group OOM kills at this level.", 1 },
	{ "tasks_current", "tasks", "Tasks including threads and descendants.",
		1 },
	{ "tasks_max", "tasks_limit", "Finite task limit.", 1 },
	{ "tasks_max_events", "tasks_limit_events_total", "Task limit events.",
		1 },
	{ "io_read_bytes", "io_read_bytes_total",
		"Bytes read from block devices.", 1 },
	{ "io_write_bytes", "io_written_bytes_total",
		"Bytes written to block devices.", 1 },
	{ "io_read_ops", "io_reads_total", "Read operations on block devices.",
		1 },
	{ "io_write_ops", "io_writes_total",
		"Write operations on block devices.", 1 }
};

string escape_label(const string &value)
{
	string result;
	for (size_t i = 0; i < value.size(); ++i) {
		if (value[i] == '\n')
			result += "\\n";
		else {
			if (value[i] == '\\' || value[i] == '"')
				result += '\\';
			result += value[i];
		}
	}
	return result;
}

typedef std::map<string, string> Families;

void emit(Families &families, const string &name, const char *help,
	const string &labels, const string &value)
{
	string &family = families[name];
	const string full = "acl_master_resource_" + name;
	if (family.empty()) {
		bool counter = name.size() > 6
			&& name.compare(name.size() - 6, 6, "_total") == 0;
		family = "# HELP " + full + " " + help + "\n# TYPE " + full
			+ (counter ? " counter\n" : " gauge\n");
	}
	family += full + "{" + labels + "} " + value + "\n";
}

void sample(Families &families, acl::json_node &row, const Metric &m,
	const string &labels)
{
	acl::json_node *v = row[m.key];
	// Missing, unreadable and unlimited values are not zero.
	if (!v || (!v->is_number() && !v->is_double()) || !v->get_text())
		return;
	if (m.divisor == 1) {
		emit(families, m.name, m.help, labels, v->get_text());
		return;
	}
	char buf[64];
	snprintf(buf, sizeof(buf), "%.15g",
		strtod(v->get_text(), NULL) / m.divisor);
	emit(families, m.name, m.help, labels, buf);
}

void pressure_samples(
	Families &families, acl::json_node &row, const string &labels)
{
	const char *resources[] = { "cpu", "memory", "io" };
	const char *modes[] = { "some", "full" };
	for (auto resource : resources) {
		string prefix = labels + ",resource=\"" + resource;
		for (auto mode : modes) {
			string key = string(resource) + "_pressure_" + mode
				+ "_total_usec";
			Metric pressure = { key.c_str(),
				"pressure_stall_seconds_total",
				"Cumulative pressure stall time by "
				"resource and stall mode.",
				1e6 };
			string tags = prefix + "\",mode=\"" + mode + "\"";
			sample(families, row, pressure, tags);
		}
	}
}
} // namespace

void master_prometheus(acl::string &body)
{
	Families families;
	std::vector<ResourceTarget> targets;
	master_resource_targets(targets);
	std::vector<ResourceEvent> alerts;
	master_alerts(alerts);
	typedef std::map<std::pair<string, string>, unsigned> Counts;
	Counts counts;
	std::map<int, unsigned> worker_counts;
	for (size_t i = 0; i < alerts.size(); ++i) {
		const ResourceEvent &e = alerts[i];
		if (e.pid)
			++worker_counts[e.pid];
		else
			++counts[std::make_pair(e.group_path,
				e.kind == "group" ? string() : e.conf)];
	}
	for (size_t i = 0; i < targets.size(); ++i) {
		const ResourceTarget &t = targets[i];
		const char *kind = t.conf.empty() ? "group" : "service";
		string labels = string("kind=\"") + (t.pid ? "worker" : kind)
			+ "\",group=\"" + escape_label(t.group) + "\",conf=\""
			+ escape_label(t.conf) + "\"";
		// Keep all existing flat series stable. A separate hierarchy
		// metric also describes roots and inactive groups without a
		// live cgroup.
		if (t.pid) {
			char id[32];
			snprintf(id, sizeof(id), ",pid=\"%d\"", t.pid);
			labels += id;
		}
		if (t.group_path.find('/') != string::npos)
			labels += ",group_path=\"" + escape_label(t.group_path)
				+ "\"";
		acl::json snapshot;
		acl::json_node &row = snapshot.get_root();
		master_resource_stats(t, row, true);
		if (t.conf.empty()) {
			string tags = "group=\"" + escape_label(t.group);
			tags += "\",parent_group=\""
				+ escape_label(t.parent_group());
			tags += "\",group_path=\"" + escape_label(t.group_path)
				+ "\"";
			emit(families, "group_depth",
				"Group nesting depth, starting at one.", tags,
				row["group_depth"]->get_text());
		}
		emit(families, "info",
			"Resource identity and current binding state.",
			labels + ",state=\"" + row["state"]->get_text() + "\"",
			"1");
		char count[32];
		snprintf(count, sizeof(count), "%u",
			t.pid ? worker_counts[t.pid]
			      : counts[std::make_pair(t.group_path, t.conf)]);
		emit(families, "active_alerts", "Active threshold violations.",
			labels, count);
		for (size_t n = 0; n < sizeof(metrics) / sizeof(metrics[0]);
			++n)
			sample(families, row, metrics[n], labels);

		pressure_samples(families, row, labels);
	}
	for (Families::const_iterator it = families.begin();
		it != families.end(); ++it)
		body.append(it->second.c_str());
	if (families.empty())
		body.append("# No registered resource targets\n");
}
