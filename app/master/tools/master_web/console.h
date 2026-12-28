#pragma once
int create_access(const char* path, const char* endpoint);
bool console_api(HttpRequest& req, HttpResponse& res);

void set_console_path(const char* path);
void recover_releases();
