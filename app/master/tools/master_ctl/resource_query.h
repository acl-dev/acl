#pragma once
#include <string>
#include <vector>

bool resource_query(const char *server, const char *cmd, const char *selector,
	bool json_output, unsigned interval, const std::vector<std::string> &limits = std::vector<std::string>());
