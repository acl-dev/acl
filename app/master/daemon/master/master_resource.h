#ifndef ACL_MASTER_RESOURCE_H
#define ACL_MASTER_RESOURCE_H

#include "master.h"

void master_resource_groups_load();
void master_resource_shutdown();
bool master_resource_load(ACL_MASTER_SERV *, ACL_XINETD_CFG_PARSER *);
bool master_resource_prepare(ACL_MASTER_SERV *);
bool master_resource_join(const ACL_MASTER_RESOURCE *);
ACL_MASTER_RESOURCE *master_resource_retain(ACL_MASTER_RESOURCE *);
void master_resource_release(ACL_MASTER_RESOURCE *);

#endif
