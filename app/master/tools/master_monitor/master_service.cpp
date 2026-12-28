#include "stdafx.h"
#include <signal.h>
#include <sstream>
#include "json/service_struct.h"
#include "json/service_struct.gson.h"
#include "ipc_monitor.h"
#include "tools.h"
#include "guard_report.h"

#include "daemon/json/serialize.h"

#include "master_service.h"

char *var_cfg_guard_manager;
static char *resource_manager;

acl::master_str_tbl var_conf_str_tab[] = {
	{ "resource_guard_manager", "", &resource_manager },
	{ "guard_manager", "master.domain:8390", &var_cfg_guard_manager },

	{ 0, 0, 0 }
};

acl::master_bool_tbl var_conf_bool_tab[] = {

	{ 0, 0, 0 }
};

static int  var_cfg_conn_timeout;
static int  var_cfg_rw_timeout;
static int  var_cfg_connection_idle;

acl::master_int_tbl var_conf_int_tab[] = {
	{ "conn_timeout", 30, &var_cfg_conn_timeout, 0, 0 },
	{ "rw_timeout", 30, &var_cfg_rw_timeout, 0, 0 },
	{ "connetion_idle", 30, &var_cfg_connection_idle, 0, 0 },

	{ 0, 0 , 0 , 0, 0 }
};

acl::master_int64_tbl var_conf_int64_tab[] = {
	{ 0, 0 , 0 , 0, 0 }
};


//////////////////////////////////////////////////////////////////////////

master_service::master_service(void)
: service_exit_(false)
, monitor_(NULL)
{
}

master_service::~master_service(void)
{
}

void master_service::handle(const acl::string& data)
{
	service_dead_res_t res;

	acl::url_coder coder;
	coder.decode(data);
	// A resource event describes a cgroup, never an individual dead PID.
	// Do this before legacy version probing and service_dead forwarding.
	const char *info = coder.get("info");
	const char *pid_text = coder.get("pid");
	if (info && pid_text && !strcmp(pid_text, "0") && !strncmp(info, "resource ", 9)) {
		const char *conf = coder.get("conf");
		const char *rcpt = coder.get("rcpt");
		const char *path = coder.get("path");
		std::istringstream fields(info);
		std::string type, scope, group, state;
		if (!(fields >> type >> scope >> group >> state) || !conf || !*conf
			|| (scope != "scope=group" && scope != "scope=service" && scope != "scope=worker")
			|| group.find("group=") != 0 || (state != "event=high"
			&& state != "event=recovered" && state != "event=oom")) {
			logger_warn("invalid resource alert");
			return;
		}
		acl::json record;
		acl::json_node &root = record.get_root();
		root.add_text("cmd", "resource_alert").add_number("timestamp", time(NULL))
			.add_text("kind", scope.substr(6).c_str()).add_text("group", group.substr(6).c_str())
			.add_text("event", state.substr(6).c_str())
			.add_text("conf", conf).add_text("path", path ? path : "")
			.add_text("rcpt", rcpt ? rcpt : "").add_text("info", info);
		std::string token;
		long long worker_pid = 0;
		while (fields >> token) {
			if (scope == "scope=worker" && token.find("worker_pid=") == 0) {
				const char *id = token.c_str() + 11;
				if (worker_pid || id[strspn(id, "0123456789")]) return;
				worker_pid = strtoll(id, NULL, 10);
			}
			if (token.find("group_path=") == 0) {
				root.add_text("group_path", token.substr(11).c_str());
			}
		}
		if (scope == "scope=worker") {
			if (worker_pid <= 0 || worker_pid > 2147483647) return;
			root.add_number("pid", worker_pid);
		}
		const acl::string &body = root.to_string();
		logger("resource_alert=|%s|", body.c_str());
		if (resource_manager && *resource_manager) {
			guard_report report(resource_manager, ipc_, 10, 10);
			if (!report.report(body)) logger_error("resource alert report failed");
		}
		return;
	}
	const char* ptr = coder.get("path");
	if (ptr && *ptr)
		res.path = ptr;

	ptr = coder.get("conf");
	if (ptr && *ptr)
		res.conf = ptr;

	ptr = coder.get("pid");
	if (ptr && *ptr)
	{
		int pid = atoi(ptr);
		res.pid = pid;
	}
	else
		res.pid = -1;

	ptr = coder.get("ver");
	if (ptr && *ptr)
	{
		if (strcasecmp(ptr, "-v") == 0 && !res.path.empty())
			tools::get_version(res.path, res.version);
		else
			res.version = ptr;
	}

	ptr = coder.get("rcpt");
	if (ptr && *ptr)
		res.rcpt = ptr;

	ptr = coder.get("info");
	if (ptr && *ptr)
		res.info = ptr;

	res.status = 200;
	res.cmd    = "service_dead";

	acl::string body;
	serialize<service_dead_res_t>(res, body);
	guard_report report(var_cfg_guard_manager, ipc_, 10, 10);
	report.report(body);
	logger("report=|%s|", body.c_str());
}

void master_service::on_accept(acl::socket_stream& conn)
{
	conn.set_rw_timeout(10);

	acl::string buf;

	while (true)
	{
		if (conn.gets(buf) == false)
			break;

		if (!buf.empty())
			handle(buf);
	}
}

void master_service::proc_pre_jail(void)
{
	//logger(">>>proc_pre_jail<<<");
}

void master_service::proc_on_listen(acl::server_socket&)
{
	//logger(">>>listen %s ok<<<", ss.get_addr());
}

void master_service::proc_on_init(void)
{
	//logger(">>>proc_on_init<<<");

	ipc_.set_limit(0)
		.set_idle(30)
		.set_conn_timeout(var_cfg_conn_timeout)
		.set_rw_timeout(var_cfg_rw_timeout);

	monitor_ = new ipc_monitor(ipc_, var_cfg_connection_idle, service_exit_);
	monitor_->set_detachable(false);
	monitor_->start();
}

static void wait_timeout(int)
{
	exit (1);
}

void master_service::proc_on_exit(void)
{
	//logger(">>>proc_on_exit<<<");
	service_exit_ = true;
	signal(SIGALRM, wait_timeout);
	alarm(10);
	monitor_->wait();
	delete monitor_;
}

bool master_service::proc_on_sighup(acl::string&)
{
	logger(">>>proc_on_sighup<<<");
	return true;
}
