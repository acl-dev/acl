#include "stdafx.h"
#include "master.h"
#include "master_params.h"
#include "master_stats.h"
#include <map>
#include <algorithm>
#include <sys/stat.h>
#include <time.h>

using acl::json_node;
using std::string;

#ifdef __linux__
namespace
{
typedef std::map<string, long long> Counters;
const long long missing = -1;

long long counter(const Counters &values, const char *key)
{
	Counters::const_iterator it = values.find(key);
	return it == values.end() ? missing : it->second;
}

Counters read_counters(const string &file)
{
	Counters values;
	FILE *fp = fopen(file.c_str(), "r");
	if (!fp)
		return values;
	char key[64];
	long long n;
	while (fscanf(fp, "%63s %lld", key, &n) == 2)
		values[key] = n;
	fclose(fp);
	return values;
}

void metric(json_node &node, const char *key, long long value)
{
	if (value < 0)
		node.add_null(key);
	else
		node.add_number(key, value);
}

void ratio(json_node &node, const char *key, double percent)
{
	if (percent < 0)
		node.add_null(key);
	else
		node.add_double(key, percent, 2);
}

void notify(const ResourceAlerts &policy, const char *event)
{
	string desc = "resource scope=";
	desc += policy.kind();
	desc += " group=" + policy.group + " " + event;
	if (policy.pid) {
		char id[32];
		snprintf(id, sizeof(id), " worker_pid=%d", policy.pid);
		desc += id;
	}
	if (policy.group_path.find('/') != string::npos)
		desc += " group_path=" + policy.group_path;
	acl_msg_warn("%s conf=%s", desc.c_str(), policy.conf.c_str());
	if (policy.address.empty())
		return;
	// Do not retain unbounded notifications when the monitor is offline.
	if (!acl_var_master_thread_pool
		|| acl_pthread_pool_qlen(acl_var_master_thread_pool) >= 256) {
		acl_msg_warn("resource notification skipped for %s",
			policy.conf.c_str());
		return;
	}
	master_warning(policy.address.c_str(), policy.recipients.c_str(),
		policy.executable.c_str(), policy.conf.c_str(),
		policy.version.c_str(), 0, desc.c_str());
}

struct Threshold {
	bool active, pending;
	ResourceEvent current;
	Threshold() : active(false), pending(false) {}

	void check(const ResourceAlerts &policy, const char *metric_name,
		int limit, double value)
	{
		// Require two consecutive valid samples for either transition.
		if (active && value >= 0)
			current.usage = value;
		if (value < 0 || (value >= limit) == active) {
			pending = false;
			return;
		}
		if (!pending) {
			pending = true;
			return;
		}
		active = !active;
		current = ResourceEvent(policy, active ? "high" : "recovered",
			metric_name, value, limit, time(NULL));
		master_record_event(current);
		pending = false;
		char buf[160];
		snprintf(buf, sizeof(buf),
			"event=%s metric=%s "
			"usage_percent=%.2f threshold_percent=%d",
			active ? "high" : "recovered", metric_name, value,
			limit);
		notify(policy, buf);
	}
};

long long read_value(
	const string &dir, const char *file, long long *period = NULL)
{
	FILE *fp = fopen((dir + "/" + file).c_str(), "r");
	if (!fp)
		return missing;
	long long value;
	bool ok = fscanf(fp, "%lld", &value) == 1;
	if (ok && period)
		ok = fscanf(fp, "%lld", period) == 1;
	fclose(fp);
	return ok ? value : missing;
}

double utilization(const string &dir, const char *current, const char *maximum)
{
	long long used = read_value(dir, current);
	long long limit = read_value(dir, maximum);
	return used >= 0 && limit > 0 ? used * 100.0 / limit : -1;
}

struct Alerts {
	ResourceAlerts policy;
	Threshold cpu, memory, tasks;
	Counters baseline;

	void record_oom(Counters &now)
	{
		long long oom = now["oom"] - baseline["oom"];
		long long kills = now["oom_kill"] - baseline["oom_kill"];
		long long groups = counter(now, "oom_group_kill")
			- counter(baseline, "oom_group_kill");
		if (oom < 0 || kills < 0 || groups < 0
			|| !(oom || kills || groups))
			return;
		long long local = missing;
		if (now.count("local_oom") && baseline.count("local_oom")
			&& now["local_oom"] >= baseline["local_oom"])
			local = now["local_oom"] - baseline["local_oom"];
		master_record_event(
			ResourceEvent(policy, oom, kills, groups, local));
		char buf[192];
		snprintf(buf, sizeof(buf),
			"event=oom oom_delta=%lld oom_kill_delta=%lld "
			"oom_group_kill_delta=%lld local_oom_delta=%lld",
			oom, kills, groups, local);
		notify(policy, buf);
	}

	void events(const string &dir)
	{
		if (!policy.oom)
			return;
		Counters now = read_counters(dir + "/memory.events");
		if (!now.count("oom") || !now.count("oom_kill"))
			return;
		if (!baseline.empty() && now["oom"] == baseline["oom"]
			&& now["oom_kill"] == baseline["oom_kill"]
			&& counter(now, "oom_group_kill")
				== counter(baseline, "oom_group_kill"))
			return;
		// Parent events include descendants. Keep a separate local
		// counter to identify which limit fired, even when the victim
		// is in another leaf.
		if (policy.is_group || policy.has_workers) {
			Counters local =
				read_counters(dir + "/memory.events.local");
			if (local.count("oom"))
				now["local_oom"] = local["oom"];
		} else {
			now["local_oom"] = now["oom"];
		}
		if (!baseline.empty())
			record_oom(now);
		baseline.swap(now);
	}

	void configure(const string &dir, const ResourceAlerts &next)
	{
		if (next.cpu != policy.cpu)
			cpu = Threshold();
		if (next.memory != policy.memory)
			memory = Threshold();
		if (next.tasks != policy.tasks)
			tasks = Threshold();
		if (next.oom != policy.oom)
			baseline.clear();
		policy = next;
		if (baseline.empty())
			events(dir);
	}

	void check(const string &dir, double usage)
	{
		events(dir);
		if (policy.cpu) {
			long long period = 0;
			long long quota = read_value(dir, "cpu.max", &period);
			double percent = -1;
			if (quota > 0 && period > 0 && usage >= 0)
				percent = usage * period / quota;
			cpu.check(policy, "cpu", policy.cpu, percent);
		}
		if (policy.memory) {
			double percent = utilization(
				dir, "memory.current", "memory.max");
			memory.check(policy, "memory", policy.memory, percent);
		}
		if (policy.tasks)
			tasks.check(policy, "tasks", policy.tasks,
				utilization(dir, "pids.current", "pids.max"));
	}
};

// A single monotonic sample window is shared by all clients. Polling the
// HTTP endpoint never advances the baseline or sleeps in the event loop.
struct Sample {
	ResourceLimits limits;
	Alerts alerts;
	unsigned refs;
	ino_t inode;
	long long at, usage, periods, throttled, elapsed;
	double cpu, throttle;

	Sample()
	    : refs(0), inode(0), at(0), usage(-1), periods(-1), throttled(-1),
	      elapsed(-1), cpu(-1), throttle(-1)
	{
	}

	void update(const string &path)
	{
		struct timespec ts;
		struct stat st;
		cpu = throttle = -1;
		elapsed = -1;
		if (stat(path.c_str(), &st) < 0
			|| clock_gettime(CLOCK_MONOTONIC, &ts) < 0) {
			at = 0;
			alerts.cpu.pending = alerts.memory.pending =
				alerts.tasks.pending = false;
			return;
		}
		long long now = ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
		Counters values = read_counters(path + "/cpu.stat");
		long long used = counter(values, "usage_usec");
		long long total = counter(values, "nr_periods");
		long long limited = counter(values, "nr_throttled");
		if (at && now > at && st.st_ino == inode && usage >= 0
			&& used >= usage) {
			elapsed = now - at;
			cpu = (used - usage) * 100.0 / elapsed;
			if (periods >= 0 && total > periods && throttled >= 0
				&& limited >= throttled) {
				double change = (limited - throttled) * 100.0;
				throttle = change / (total - periods);
			}
		}
		if (inode && inode != st.st_ino) {
			ResourceAlerts config = alerts.policy;
			alerts = Alerts();
			alerts.configure(path, config);
		}
		at = now;
		inode = st.st_ino;
		usage = used;
		periods = total;
		throttled = limited;
	}
};

typedef std::map<string, Sample> Samples;
Samples samples;
bool scheduled;

void sample_timer(int, ACL_EVENT *, void *);

void schedule()
{
	if (!scheduled && !samples.empty()) {
		acl_event_request_timer(acl_var_master_global_event,
			sample_timer, NULL, 1000000, 0);
		scheduled = true;
	}
}

void sample_timer(int, ACL_EVENT *, void *)
{
	scheduled = false;
	for (Samples::iterator it = samples.begin(); it != samples.end();
		++it) {
		it->second.update(it->first);
		if (it->second.at)
			it->second.alerts.check(it->first, it->second.cpu);
	}
	schedule();
}

// Keep "max" distinct from missing/unreadable kernel counters.
long long scalar(
	json_node &node, const string &dir, const char *file, const char *key)
{
	FILE *fp = fopen((dir + "/" + file).c_str(), "r");
	char text[64];
	bool ok = fp && fscanf(fp, "%63s", text) == 1;
	if (fp)
		fclose(fp);
	if (ok && !strcmp(text, "max")) {
		node.add_text(key, "max");
		return missing;
	}
	long long n = ok ? strtoll(text, NULL, 10) : missing;
	metric(node, key, n);
	return n;
}

void cpu_limit(json_node &node, const string &dir)
{
	FILE *fp = fopen((dir + "/cpu.max").c_str(), "r");
	char quota[64];
	long long period = 0;
	bool ok = fp && fscanf(fp, "%63s %lld", quota, &period) == 2
		&& period > 0;
	if (fp)
		fclose(fp);
	metric(node, "cpu_period_us", ok ? period : missing);
	if (!ok)
		node.add_null("cpu_limit_percent");
	else if (!strcmp(quota, "max"))
		node.add_text("cpu_limit_percent", "max");
	else
		node.add_double("cpu_limit_percent",
			strtoll(quota, NULL, 10) * 100.0 / period, 2);
}

void io_stats(json_node &node, const string &dir)
{
	FILE *fp = fopen((dir + "/io.stat").c_str(), "r");
	Counters sums;
	if (fp) {
		// Each device contributes one line. Field order varies by
		// kernel.
		sums["rbytes"] = sums["wbytes"] = sums["rios"] = sums["wios"] =
			0;
		char token[128];
		while (fscanf(fp, "%127s", token) == 1) {
			char *eq = strchr(token, '=');
			if (!eq)
				continue;
			*eq++ = 0;
			Counters::iterator it = sums.find(token);
			if (it != sums.end())
				it->second += strtoll(eq, NULL, 10);
		}
		if (ferror(fp))
			sums.clear();
		fclose(fp);
	}
	metric(node, "io_read_bytes", counter(sums, "rbytes"));
	metric(node, "io_write_bytes", counter(sums, "wbytes"));
	metric(node, "io_read_ops", counter(sums, "rios"));
	metric(node, "io_write_ops", counter(sums, "wios"));
}

void pressure(json_node &node, const string &dir, const char *resource)
{
	FILE *fp = fopen((dir + "/" + resource + ".pressure").c_str(), "r");
	if (!fp)
		return;
	char type[16];
	double avg10, avg60, avg300;
	long long total;
	while (fscanf(fp, "%15s avg10=%lf avg60=%lf avg300=%lf total=%lld",
		       type, &avg10, &avg60, &avg300, &total)
		== 5) {
		string prefix = string(resource) + "_pressure_" + type + "_";
		ratio(node, (prefix + "avg10").c_str(), avg10);
		ratio(node, (prefix + "avg60").c_str(), avg60);
		ratio(node, (prefix + "avg300").c_str(), avg300);
		metric(node, (prefix + "total_usec").c_str(), total);
	}
	fclose(fp);
}
} // namespace

ResourceLimits *master_live_limits(const string &path)
{
	Samples::iterator it = samples.find(path);
	struct stat st;
	if (it == samples.end() || lstat(path.c_str(), &st)
		|| !S_ISDIR(st.st_mode) || it->second.inode != st.st_ino)
		return NULL;
	return &it->second.limits;
}

void master_monitor_attach(const string &path, const ResourceAlerts &policy,
	const ResourceSettings &limits, unsigned generation)
{
	if (path.empty())
		return;
	Sample &sample = samples[path];
	if (!policy.is_group || sample.limits.generation != generation) {
		sample.limits.configured = sample.limits.effective = limits;
		sample.limits.generation = generation;
	}
	sample.alerts.configure(path, policy);
	if (++sample.refs == 1) {
		sample.update(path);
		schedule();
	}
}

void master_monitor_set_pid(const string &path, int pid)
{
	samples.find(path)->second.alerts.policy.pid = pid;
}

void master_monitor_detach(const string &path)
{
	if (path.empty())
		return;
	Samples::iterator it = samples.find(path);
	if (it != samples.end() && --it->second.refs == 0) {
		struct stat st;
		if (it->second.alerts.policy.oom && !stat(path.c_str(), &st)
			&& st.st_ino == it->second.inode)
			it->second.alerts.events(path);
		const ResourceAlerts &owner = it->second.alerts.policy;
		if (!owner.pid)
			master_policy_end(
				owner.is_group ? owner.group : owner.conf,
				path);
		samples.erase(it);
	}
}
#endif

void master_resource_stats(
	const ResourceTarget &target, json_node &node, bool detail)
{
	bool group = target.conf.empty();
	if (target.pid)
		node.add_number("pid", target.pid);
	node.add_text(
		"kind", target.pid ? "worker" : group ? "group" : "service");
	node.add_text("group", target.group.c_str());
	node.add_number("proc_total", target.workers);
	if (!target.group_path.empty()) {
		node.add_text("group_path", target.group_path.c_str());
		node.add_text("parent_group", target.parent_group().c_str());
		const string &path = target.group_path;
		node.add_number("group_depth",
			1 + std::count(path.begin(), path.end(), '/'));
	}
	if (group) {
		node.add_number("services", target.services);
		node.add_number("direct_services", target.direct_services);
	} else {
		node.add_text("conf", target.conf.c_str());
		if (target.score.empty())
			node.add_null("oom_score_adj");
		else
			node.add_number(
				"oom_score_adj", atoi(target.score.c_str()));
	}
	if (!group && !target.pid)
		node.add_text("base_fields", target.base_fields.c_str());
	const string &dir = target.path;
	if (dir.empty()) {
		node.add_text("state", group ? "inactive" : "unmanaged");
		return;
	}
#ifdef __linux__
	node.add_text("cgroup", dir.c_str());
	struct stat st;
	if (stat(dir.c_str(), &st) < 0 || !S_ISDIR(st.st_mode)) {
		node.add_text("state", "unavailable");
		return;
	}
	node.add_text("state", "active");
	Samples::const_iterator it = samples.find(dir);
	if (it != samples.end() && it->second.inode == st.st_ino) {
		ratio(node, "cpu_usage_percent", it->second.cpu);
		ratio(node, "cpu_throttled_percent", it->second.throttle);
		metric(node, "sample_usec", it->second.elapsed);
	}
	cpu_limit(node, dir);
	long long current =
		scalar(node, dir, "memory.current", "memory_current");
	long long maximum = scalar(node, dir, "memory.max", "memory_max");
	ratio(node, "memory_usage_percent",
		maximum > 0 && current >= 0 ? current * 100.0 / maximum : -1);
	scalar(node, dir, "pids.current", "tasks_current");
	scalar(node, dir, "pids.max", "tasks_max");
	Counters memory = read_counters(dir + "/memory.events");
	metric(node, "oom", counter(memory, "oom"));
	metric(node, "oom_kill", counter(memory, "oom_kill"));
	metric(node, "oom_group_kill", counter(memory, "oom_group_kill"));
	master_policy_info(target, node);
	if (!detail)
		return;
	if (it != samples.end()
		&& it->second.limits.effective != it->second.limits.configured)
		node.add_number("runtime_override", 1);
	scalar(node, dir, "memory.low", "memory_low");
	scalar(node, dir, "memory.min", "memory_min");
	scalar(node, dir, "memory.oom.group", "memory_oom_group");

	Counters cpu = read_counters(dir + "/cpu.stat");
	metric(node, "cpu_usage_usec", counter(cpu, "usage_usec"));
	metric(node, "cpu_user_usec", counter(cpu, "user_usec"));
	metric(node, "cpu_system_usec", counter(cpu, "system_usec"));
	metric(node, "cpu_periods", counter(cpu, "nr_periods"));
	metric(node, "cpu_throttled_count", counter(cpu, "nr_throttled"));
	metric(node, "cpu_throttled_usec", counter(cpu, "throttled_usec"));
	scalar(node, dir, "cpu.weight", "cpu_weight");
	scalar(node, dir, "cpu.max.burst", "cpu_burst_us");
	scalar(node, dir, "memory.peak", "memory_peak");
	scalar(node, dir, "memory.high", "memory_high");
	scalar(node, dir, "memory.swap.current", "memory_swap_current");
	scalar(node, dir, "memory.swap.max", "memory_swap_max");
	metric(node, "memory_high_events", counter(memory, "high"));
	metric(node, "memory_max_events", counter(memory, "max"));
	Counters local = read_counters(dir + "/memory.events.local");
	metric(node, "local_oom", counter(local, "oom"));
	metric(node, "local_oom_kill", counter(local, "oom_kill"));
	metric(node, "local_oom_group_kill", counter(local, "oom_group_kill"));
	metric(node, "tasks_max_events",
		counter(read_counters(dir + "/pids.events"), "max"));
	io_stats(node, dir);
	pressure(node, dir, "cpu");
	pressure(node, dir, "memory");
	pressure(node, dir, "io");
#else
	(void)detail;
#endif
}

void master_alerts(std::vector<ResourceEvent> &out)
{
#ifdef __linux__
	for (Samples::const_iterator it = samples.begin(); it != samples.end();
		++it) {
		const Alerts &a = it->second.alerts;
		if (a.cpu.active)
			out.push_back(a.cpu.current);
		if (a.memory.active)
			out.push_back(a.memory.current);
		if (a.tasks.active)
			out.push_back(a.tasks.current);
	}
#else
	(void)out;
#endif
}
