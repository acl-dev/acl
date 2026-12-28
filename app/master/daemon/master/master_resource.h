#ifndef ACL_MASTER_RESOURCE_H
#define ACL_MASTER_RESOURCE_H

#include "master.h"
#include <string>
#include <map>
int master_topology(const std::string &, std::map<std::string, std::string> &,
	const std::string &, const char *&, std::string &);
void master_migration_recover();

enum { MASTER_GROUP_DEPTH = 16 };
void master_resource_recover();
void master_resource_start_cleanup();
bool master_resource_parent_check(const ACL_MASTER_RESOURCE *);
bool master_resource_valid_group(const std::string &);
#ifdef __linux__
bool master_resource_lock();
std::string master_resource_instance();
std::string master_resource_service_id(const char *);
bool master_resource_active(const std::string &);
bool master_resource_blocked(const char *);
void master_resource_retired(const std::string &);
#endif
void master_resource_groups_load();
void master_resource_shutdown();
bool master_resource_load(ACL_MASTER_SERV *, ACL_XINETD_CFG_PARSER *);
bool master_resource_prepare(ACL_MASTER_SERV *);
bool master_worker_prepare(const ACL_MASTER_RESOURCE *, std::string &);
void master_worker_started(
	const ACL_MASTER_RESOURCE *, const std::string &, int);
void master_worker_exit(int);
bool master_resource_join(const ACL_MASTER_RESOURCE *, const std::string &);
ACL_MASTER_RESOURCE *master_resource_retain(ACL_MASTER_RESOURCE *);
void master_resource_release(ACL_MASTER_RESOURCE *);

#endif
