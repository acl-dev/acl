#include "stdafx.h"
#include "master_params.h"
#include "master_resource.h"

#ifdef __linux__
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <map>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

using std::string;
typedef std::set<string> Paths;

// Only startup (under the instance lock, before any fork) may send signals.
// Later callbacks only try rmdir, never evict tasks from a reused cgroup.
static Paths pending;
static bool ignore_orphans;
static int cleanup_interval;
static bool timer_pending;

// The existing .master.lock protects queue_directory. Resource identity
// follows the configuration directory, even if the queue path is changed.
// Hold this independent lock until process exit; workers close it on exec.
bool master_resource_lock()
{
	static int lock_fd = -1;
	if (lock_fd >= 0)
		return true;
	int fd = open(
		acl_var_master_conf_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) < 0) {
		acl_msg_error("resource: cannot lock instance %s: %s",
			acl_var_master_conf_dir, strerror(errno));
		if (fd >= 0)
			close(fd);
		return false;
	}
	lock_fd = fd;
	return true;
}

static bool trusted_dir(const string &path)
{
	struct stat st;
	return lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)
		&& st.st_uid == geteuid() && !(st.st_mode & 0022);
}

// Failure to read the state of an existing subtree must not grant permission
// to start a duplicate service or to signal unknown tasks.
static int populated(const string &path)
{
	FILE *fp = fopen((path + "/cgroup.events").c_str(), "r");
	if (!fp)
		return errno == ENOENT ? 0 : -1;
	char key[64];
	int value, result = -1;
	while (fscanf(fp, "%63s %d", key, &value) == 2) {
		if (strcmp(key, "populated") == 0) {
			result = value;
			break;
		}
	}
	fclose(fp);
	return result;
}

static bool service_name(const string &name)
{
	return name.size() == 24 && name.compare(0, 8, "service-") == 0
		&& name.find_first_not_of("0123456789abcdef", 8)
		== string::npos;
}

static bool worker_name(const string &name)
{
	return name.size() == 23 && name.compare(0, 7, "worker-") == 0
		&& name.find_first_not_of("0123456789abcdef", 7)
		== string::npos;
}

static void discover(const string &dir, unsigned depth, bool service = false)
{
	DIR *dp = opendir(dir.c_str());
	if (!dp) {
		acl_msg_fatal("resource: cannot inspect %s: %s", dir.c_str(),
			strerror(errno));
	}
	for (;;) {
		errno = 0;
		struct dirent *entry = readdir(dp);
		if (!entry) {
			if (!errno)
				break;
			acl_msg_fatal("resource: scan %s: %s",
				dir.c_str(), strerror(errno));
			break;
		}
		string name = entry->d_name;
		bool group = name.compare(0, 6, "group-") == 0
			&& master_resource_valid_group(name.substr(6));
		if (service ? !worker_name(name)
			    : (!group && !service_name(name)))
			continue;
		string path = dir + "/" + name;
		if (!trusted_dir(path)) {
			acl_msg_fatal(
				"resource: untrusted cgroup %s", path.c_str());
		}
		if (group && depth >= MASTER_GROUP_DEPTH) {
			acl_msg_fatal("resource: excessive group nesting in %s",
				path.c_str());
		}
		if (group) {
			discover(path, depth + 1);
		} else if (!service) {
			discover(path, depth, true);
		}
		pending.insert(path);
	}
	closedir(dp);
}

static bool is_leaf(const string &path)
{
	string name = path.substr(path.rfind('/') + 1);
	return service_name(name) || worker_name(name);
}

#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
static bool read_members(const string &path, std::set<int> &members)
{
	FILE *fp = fopen((path + "/cgroup.procs").c_str(), "r");
	if (!fp)
		return false;
	int pid;
	while (fscanf(fp, "%d", &pid) == 1) {
		if (pid > 1 && pid != getpid())
			members.insert(pid);
	}
	bool ok = feof(fp) && !ferror(fp);
	fclose(fp);
	return ok;
}

static void signal_orphan(const string &path, int pid, int fd, int sig)
{
	acl_msg_warn(
		"resource: orphan %s pid=%d signal=%d", path.c_str(), pid, sig);
	if (syscall(SYS_pidfd_send_signal, fd, sig, NULL, 0) < 0
		&& errno != ESRCH) {
		acl_msg_error(
			"resource: signal orphan %d: %s", pid, strerror(errno));
	}
}

static void pin_members(std::set<int>::iterator &it,
	std::set<int>::iterator end, std::map<int, int> &fds)
{
	while (it != end && fds.size() < 64) {
		int pid = *it++;
		int fd = (int)syscall(SYS_pidfd_open, pid, 0);
		if (fd >= 0) {
			fds[pid] = fd;
		} else if (errno != ESRCH) {
			acl_msg_error("resource: pidfd_open %d: %s", pid,
				strerror(errno));
			break;
		}
	}
}
#endif

static void signal_members(const string &path, int sig)
{
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
	// Pin identities in bounded batches, then confirm membership again.
	// Never fall back to kill(numeric_pid) if pidfds are unavailable.
	std::set<int> first;
	if (!read_members(path, first)) {
		acl_msg_error("resource: cannot list orphan processes in %s",
			path.c_str());
		return;
	}
	std::set<int>::iterator it = first.begin();
	while (it != first.end()) {
		std::map<int, int> fds;
		pin_members(it, first.end(), fds);
		std::set<int> current;
		bool ok = read_members(path, current);
		for (std::map<int, int>::iterator f = fds.begin();
			f != fds.end(); ++f) {
			if (ok && current.count(f->first))
				signal_orphan(path, f->first, f->second, sig);
			close(f->second);
		}
		if (!ok || fds.empty())
			return;
	}
#else
	(void)sig;
	acl_msg_error(
		"resource: pidfd support required to signal orphans in %s",
		path.c_str());
#endif
}

static long long monotonic_ms()
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void stop_orphans(Paths &live, int sig, int seconds)
{
	for (Paths::iterator it = live.begin(); it != live.end(); ++it) {
		if (populated(*it) == 1)
			signal_members(*it, sig);
	}
	// All services share one deadline, even when several workers ignore
	// TERM.
	long long end = monotonic_ms() + seconds * 1000LL;
	for (;;) {
		Paths::iterator it = live.begin();
		while (it != live.end()) {
			if (populated(*it) == 0)
				live.erase(it++);
			else
				++it;
		}
		if (live.empty() || monotonic_ms() >= end)
			return;
		usleep(20000);
	}
}

static int seconds_value(const char *name, const char *value)
{
	char *end;
	long n = strtol(value, &end, 10);
	if (*value < '0' || *value > '9' || *end || n < 0 || n > 86400) {
		acl_msg_fatal(
			"%s must be an integer between 0 and 86400", name);
	}
	return (int)n;
}

bool master_resource_blocked(const char *conf)
{
	if (pending.empty() || ignore_orphans)
		return false;
	string suffix = "/" + master_resource_service_id(conf);
	for (Paths::iterator it = pending.begin(); it != pending.end(); ++it) {
		size_t len = suffix.size();
		if (it->size() >= len
			&& it->compare(it->size() - len, len, suffix) == 0
			&& !master_resource_active(*it)
			&& populated(*it) != 0) {
			acl_msg_error(
				"resource: refusing duplicate "
				"service %s, orphan cgroup %s",
				conf, it->c_str());
			return true;
		}
	}
	return false;
}

static void cleanup_timer(int, ACL_EVENT *, void *);

static void schedule_cleanup()
{
	if (cleanup_interval && !pending.empty() && !timer_pending
		&& acl_var_master_global_event) {
		acl_event_request_timer(acl_var_master_global_event,
			cleanup_timer, NULL,
			(acl_int64)cleanup_interval * 1000000, 0);
		timer_pending = true;
	}
}

void master_resource_retired(const string &path)
{
	string parent = path.substr(0, path.rfind('/'));
	pending.insert(path);
	if (service_name(parent.substr(parent.rfind('/') + 1))) {
		pending.insert(parent);
		parent.erase(parent.rfind('/'));
	}
	while (!parent.compare(parent.rfind('/') + 1, 6, "group-")) {
		pending.insert(parent);
		parent.erase(parent.rfind('/'));
	}
	pending.insert(parent);
	schedule_cleanup();
}

static void collect()
{
	// Reverse lexical order visits children before their own parents.
	Paths keep;
	for (Paths::reverse_iterator it = pending.rbegin();
		it != pending.rend(); ++it) {
		if (master_resource_active(*it))
			continue;
		if (!trusted_dir(*it))
			continue;
		if (rmdir(it->c_str()) == 0) {
			acl_msg_info("resource: removed stale cgroup %s",
				it->c_str());
		} else if (errno != ENOENT) {
			// Active service leaves already own cleanup of their
			// ancestors.
			if (is_leaf(*it))
				keep.insert(*it);
		}
	}
	pending.clear();
	for (Paths::iterator it = keep.begin(); it != keep.end(); ++it) {
		master_resource_retired(*it);
	}
}

static void cleanup_timer(int, ACL_EVENT *, void *)
{
	timer_pending = false;
	collect();
}
#endif

void master_resource_recover()
{
#ifdef __linux__
	string policy = acl_var_master_orphan_policy;
	ignore_orphans = policy == "ignore";
	if (!ignore_orphans && policy != "refuse" && policy != "terminate"
		&& policy != "kill") {
		acl_msg_fatal(
			"invalid resource_orphan_policy: %s", policy.c_str());
	}
	int timeout = seconds_value(
		"resource_orphan_timeout", acl_var_master_orphan_timeout);
	cleanup_interval = seconds_value(
		"resource_cleanup_interval", acl_var_master_cleanup_interval);
	string instance = master_resource_instance();
	if (instance.empty())
		return;
	struct stat st;
	if (lstat(instance.c_str(), &st) < 0 && errno == ENOENT)
		return;
	if (!master_resource_lock() || !trusted_dir(instance)) {
		acl_msg_fatal("resource: cannot safely recover instance %s",
			instance.c_str());
	}
	discover(instance, 0);
	pending.insert(instance);
	Paths live;
	for (Paths::iterator it = pending.begin(); it != pending.end(); ++it) {
		if (!is_leaf(*it) || populated(*it) == 0)
			continue;
		acl_msg_warn("resource: orphan cgroup %s policy=%s",
			it->c_str(), policy.c_str());
		live.insert(*it);
	}
	if (policy == "terminate" || policy == "kill") {
		stop_orphans(live, SIGTERM, timeout);
		if (policy == "kill" && !live.empty())
			stop_orphans(live, SIGKILL, 1);
	}
#endif
}

void master_resource_start_cleanup()
{
#ifdef __linux__
	// Service registration has now claimed any reusable leaves.
	collect();
#endif
}
