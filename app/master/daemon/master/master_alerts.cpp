#include "stdafx.h"
#include "master_params.h"
#include "master_stats.h"
#include "master.h"
#include <algorithm>
#include <deque>
#include <limits.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

using acl::json_node;
using std::string;

ResourceEvent::ResourceEvent()
    : pid(0), timestamp(0), usage(0), threshold(0), oom(0), kills(0), groups(0),
      local(0)
{
}

ResourceEvent::ResourceEvent(const ResourceAlerts &p, const char *state,
	const char *name, double value, int limit, long long when)
    : pid(p.pid), timestamp(when), kind(p.kind()), group(p.group),
      group_path(p.group_path), conf(p.conf), event(state), metric(name),
      usage(value), threshold(limit), oom(0), kills(0), groups(0), local(0)
{
}

ResourceEvent::ResourceEvent(const ResourceAlerts &p, long long count,
	long long killed, long long whole, long long here)
    : pid(p.pid), timestamp(time(NULL)), kind(p.kind()), group(p.group),
      group_path(p.group_path), conf(p.conf), event("oom"), metric("memory"),
      usage(0), threshold(0), oom(count), kills(killed), groups(whole),
      local(here)
{
}

void ResourceEvent::write(json_node &row) const
{
	if (pid)
		row.add_number("pid", pid);
	row.add_number("timestamp", timestamp)
		.add_text("kind", kind.c_str())
		.add_text("group", group.c_str())
		.add_text("conf", conf.c_str())
		.add_text("event", event.c_str())
		.add_text("metric", metric.c_str());
	if (group_path.find('/') != string::npos)
		row.add_text("group_path", group_path.c_str());
	if (event == "oom") {
		row.add_number("oom_delta", oom)
			.add_number("oom_kill_delta", kills)
			.add_number("oom_group_kill_delta", groups)
			.add_number("local_oom_delta", local);
	} else {
		row.add_double("usage_percent", usage, 2)
			.add_number("threshold_percent", threshold);
	}
}

#ifdef __linux__
namespace
{
// The instance queue lock protects both generations. Keep the file split
// in memory so expiry never has to re-read or merge two files in place.
const size_t max_capacity = 10000;
size_t capacity = 256;
long long ttl;
bool timer_pending;
typedef std::deque<ResourceEvent> Entries;
struct Generation {
	string path;
	Entries entries;
	bool dirty;
	Generation() : dirty(false) {}
};
Generation previous, current;

const char *field(json_node &row, const char *key)
{
	json_node *v = row[key];
	return v && v->get_text() ? v->get_text() : "";
}

long long number(json_node &row, const char *key)
{
	json_node *v = row[key];
	return v && v->get_int64() ? *v->get_int64() : -1;
}

bool decode(const char *line, ResourceEvent &e)
{
	acl::json json;
	json.update(line);
	if (!json.finish())
		return false;
	json_node &row = json.get_root();
	e.timestamp = number(row, "timestamp");
	e.kind = field(row, "kind");
	long long pid = e.kind == "worker" ? number(row, "pid") : 0;
	if (pid < 0 || pid > 2147483647)
		return false;
	e.pid = (int)pid;
	e.conf = field(row, "conf");
	e.group = field(row, "group");
	e.group_path = field(row, "group_path");
	if (e.group_path.empty())
		e.group_path = e.group;
	e.event = field(row, "event");
	e.metric = field(row, "metric");
	if (e.timestamp < 1 || e.conf.empty()
		|| (!e.pid && e.kind != "group" && e.kind != "service"))
		return false;
	if (e.event == "oom") {
		e.oom = number(row, "oom_delta");
		e.kills = number(row, "oom_kill_delta");
		e.groups = number(row, "oom_group_kill_delta");
		e.local = number(row, "local_oom_delta");
		return e.oom >= 0 && e.kills >= 0 && e.groups >= 0;
	}
	e.threshold = (int)number(row, "threshold_percent");
	const char *value = field(row, "usage_percent");
	e.usage = atof(value);
	return *value && e.threshold > 0 && e.threshold <= 100
		&& (e.event == "high" || e.event == "recovered")
		&& (e.metric == "cpu" || e.metric == "memory"
			|| e.metric == "tasks");
}

int open_journal(const string &path, int flags)
{
	int fd = open(path.c_str(), flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK,
		0600);
	if (fd < 0)
		return -1;
	struct stat st;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid()
		|| st.st_nlink != 1 || (st.st_mode & 0077)) {
		close(fd);
		errno = EACCES;
		return -1;
	}
	return fd;
}

void restore(Generation &gen)
{
	int fd = open_journal(gen.path, O_RDONLY);
	if (fd < 0) {
		if (errno != ENOENT)
			acl_msg_warn("resource history read %s: %s",
				gen.path.c_str(), strerror(errno));
		return;
	}
	FILE *fp = fdopen(fd, "r");
	if (!fp) {
		close(fd);
		return;
	}
	// Read up to the supported maximum, not the newly configured limit.
	// Otherwise shrinking the limit on restart would keep the oldest rows.
	char line[32768];
	for (size_t i = 0; i < max_capacity && fgets(line, sizeof(line), fp);
		++i) {
		ResourceEvent e;
		if (strchr(line, '\n') && decode(line, e))
			gen.entries.push_back(e);
		else {
			acl_msg_warn("invalid resource event in %s at line %lu",
				gen.path.c_str(), (unsigned long)i + 1);
			gen.dirty = true;
		}
	}
	fclose(fp);
}

bool write_entry(int fd, const ResourceEvent &entry)
{
	acl::json json;
	entry.write(json.get_root());
	string line = json.get_root().to_string().c_str();
	line += '\n';
	size_t offset = 0;
	while (offset < line.size()) {
		ssize_t n =
			write(fd, line.data() + offset, line.size() - offset);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return false;
		offset += n;
	}
	return true;
}

bool safe_path(const string &path)
{
	int fd = open_journal(path, O_RDONLY);
	if (fd < 0)
		return errno == ENOENT;
	close(fd);
	return true;
}

// Replace only a trusted generation, never truncate the live file in place.
bool compact(Generation &gen)
{
	if (!safe_path(gen.path))
		return false;
	string tmp = gen.path + ".tmp.XXXXXX";
	int fd = mkostemp(&tmp[0], O_CLOEXEC);
	if (fd < 0)
		return false;
	bool ok = true;
	for (Entries::const_iterator it = gen.entries.begin();
		it != gen.entries.end(); ++it) {
		if (!write_entry(fd, *it)) {
			ok = false;
			break;
		}
	}
	if (close(fd))
		ok = false;
	if (ok && !rename(tmp.c_str(), gen.path.c_str()))
		return true;
	int error = errno;
	unlink(tmp.c_str());
	errno = error;
	return false;
}

struct Expired {
	long long cutoff;
	bool operator()(const ResourceEvent &e) const
	{
		return e.timestamp <= cutoff;
	}
};

void prune(Generation &gen, size_t keep, long long now)
{
	Entries &rows = gen.entries;
	size_t before = rows.size();
	if (ttl) {
		Expired expired = { now - ttl };
		rows.erase(std::remove_if(rows.begin(), rows.end(), expired),
			rows.end());
	}
	while (rows.size() > keep)
		rows.pop_front();
	if (before != rows.size())
		gen.dirty = true;
	if (gen.dirty) {
		if (compact(gen))
			gen.dirty = false;
		else
			acl_msg_warn("resource history compact %s: %s",
				gen.path.c_str(), strerror(errno));
	}
}

void expire_timer(int, ACL_EVENT *, void *);

void schedule_expiry()
{
	if (ttl && !timer_pending && acl_var_master_global_event) {
		const long long seconds = ttl < 60 ? ttl : 60;
		acl_event_request_timer(acl_var_master_global_event,
			expire_timer, NULL, seconds * 1000000, 0);
		timer_pending = true;
	}
}

void expire_timer(int, ACL_EVENT *, void *)
{
	timer_pending = false;
	if (!ttl)
		return;
	long long now = time(NULL);
	prune(current, capacity, now);
	prune(previous, capacity, now);
	schedule_expiry();
}

bool parse_policy(const char *s, bool duration, long long &value)
{
	if (!s || *s < '0' || *s > '9')
		return false;
	char *end;
	errno = 0;
	long long n = strtoll(s, &end, 10);
	if (errno)
		return false;
	if (!duration) {
		if (*end || n < 1 || n > (long long)max_capacity)
			return false;
		value = n;
		return true;
	}
	int factor = 1;
	if (*end) {
		if (end[1])
			return false;
		switch (*end) {
		case 's':
			break;
		case 'm':
			factor = 60;
			break;
		case 'h':
			factor = 3600;
			break;
		case 'd':
			factor = 86400;
			break;
		default:
			return false;
		}
	}
	if (n > INT_MAX / factor)
		return false;
	value = n * factor;
	return true;
}

bool append(const ResourceEvent &entry)
{
	int fd = open_journal(current.path, O_CREAT | O_WRONLY | O_APPEND);
	if (fd < 0)
		return false;
	bool ok = write_entry(fd, entry);
	if (close(fd))
		ok = false;
	return ok;
}
} // namespace
#endif

void master_history_configure()
{
#ifdef __linux__
	long long now = time(NULL);
	if (!current.path.empty()) {
		// A longer TTL or larger window must not revive rows that had
		// already aged out between periodic sweeps.
		prune(current, capacity, now);
		prune(previous, capacity - current.entries.size(), now);
	}
	long long count, seconds;
	if (parse_policy(acl_var_master_history_limit, false, count)
		&& parse_policy(acl_var_master_history_ttl, true, seconds)) {
		capacity = (size_t)count;
		ttl = seconds;
	} else {
		acl_msg_warn(
			"invalid resource_history_limit or "
			"resource_history_ttl, retaining previous policy");
	}
	if (current.path.empty()) {
		current.path = string(acl_var_master_queue_dir)
			+ "/resource-alerts.jsonl";
		previous.path = current.path + ".1";
		restore(previous);
		restore(current);
	}
	prune(current, capacity, now);
	prune(previous, capacity - current.entries.size(), now);
	if (timer_pending) {
		acl_event_cancel_timer(
			acl_var_master_global_event, expire_timer, NULL);
		timer_pending = false;
	}
	schedule_expiry();
#endif
}

void master_record_event(const ResourceEvent &entry)
{
#ifdef __linux__
	if (current.entries.size() >= capacity) {
		if (!current.dirty && safe_path(current.path)
			&& safe_path(previous.path)
			&& !rename(
				current.path.c_str(), previous.path.c_str())) {
			previous.entries.clear();
			previous.entries.swap(current.entries);
			previous.dirty = false;
		} else {
			acl_msg_warn("resource history rotate %s: %s",
				current.path.c_str(), strerror(errno));
			current.entries.pop_front();
			current.dirty = true;
		}
	}
	current.entries.push_back(entry);
	if (!(current.dirty ? compact(current) : append(entry))) {
		current.dirty = true;
		acl_msg_warn("resource history write %s: %s",
			current.path.c_str(), strerror(errno));
	} else
		current.dirty = false;
#else
	(void)entry;
#endif
}

void master_alert_history(std::vector<ResourceEvent> &out)
{
#ifdef __linux__
	long long cutoff = time(NULL) - ttl;
	const Generation *sources[] = { &current, &previous };
	for (int i = 0; i < 2; ++i) {
		const Entries &rows = sources[i]->entries;
		for (Entries::const_reverse_iterator it = rows.rbegin();
			it != rows.rend() && out.size() < capacity; ++it) {
			if (!ttl || it->timestamp > cutoff)
				out.push_back(*it);
		}
	}
#else
	(void)out;
#endif
}
