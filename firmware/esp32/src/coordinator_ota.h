#pragma once
class WebServer;
void coordinator_ota_routes(WebServer &server);
void coordinator_ota_poll();
void coordinator_ota_open();
const char *coordinator_version();
