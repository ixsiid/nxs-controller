cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(nxs-controller)
target_sources(app PRIVATE
	src/main.c
	src/nxs_wireless_client.c
	src/debug.c
	src/led.c
)