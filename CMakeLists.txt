cmake_minimum_required(VERSION 3.16)
project(rammon C)
if(NOT WIN32)
  message(FATAL_ERROR "RAM Altman (C) builds for Windows only")
endif()
include(FetchContent)

# Small static libcurl: email only, using Windows' own TLS.
foreach(opt BUILD_STATIC_LIBS CURL_USE_SCHANNEL CURL_DISABLE_LDAP CURL_DISABLE_LDAPS CURL_DISABLE_FTP
        CURL_DISABLE_TFTP CURL_DISABLE_TELNET CURL_DISABLE_DICT CURL_DISABLE_GOPHER CURL_DISABLE_IMAP
        CURL_DISABLE_POP3 CURL_DISABLE_RTSP CURL_DISABLE_MQTT CURL_DISABLE_FILE)
  set(${opt} ON CACHE BOOL "" FORCE)
endforeach()
foreach(opt BUILD_SHARED_LIBS BUILD_CURL_EXE BUILD_TESTING CURL_USE_LIBPSL USE_LIBIDN2 CURL_ZLIB
        CURL_BROTLI CURL_ZSTD USE_NGHTTP2 CURL_USE_LIBSSH2)
  set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(curl GIT_REPOSITORY https://github.com/curl/curl.git GIT_TAG curl-8_11_1 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(curl)

add_executable(rammon src/main.c src/core.c src/mail.c)
target_compile_definitions(rammon PRIVATE __USE_MINGW_ANSI_STDIO=1)
target_link_libraries(rammon PRIVATE libcurl_static advapi32 psapi shell32 user32)
target_link_options(rammon PRIVATE -static -s)
