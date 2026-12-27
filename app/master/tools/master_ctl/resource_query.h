#pragma once

bool resource_query(const char *server, const char *cmd, const char *selector,
	bool json_output, unsigned interval);
