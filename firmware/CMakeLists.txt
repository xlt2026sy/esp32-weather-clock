# ESP32-S3 天气时钟 —— 顶层工程文件
# 用法：idf.py --project-dir firmware -B build build
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32_weather_clock)
