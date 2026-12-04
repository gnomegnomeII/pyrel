#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET PyrelSocket;
#define PYREL_BAD_SOCKET INVALID_SOCKET
static void close_socket(PyrelSocket s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int PyrelSocket;
#define PYREL_BAD_SOCKET (-1)
static void close_socket(PyrelSocket s) { close(s); }
#endif

static void send_all(PyrelSocket s, const char *data, size_t n) {
  size_t sent = 0;
  while (sent < n) {
    int r = send(s, data + sent, (int)(n - sent), 0);
    if (r <= 0) break;
    sent += (size_t)r;
  }
}

static char *read_request(PyrelSocket s) {
  Str buf;
  str_init(&buf);
  char chunk[4096];
  for (;;) {
    int r = recv(s, chunk, sizeof(chunk), 0);
    if (r <= 0) break;
    str_write(&buf, chunk, (size_t)r);
    if (strstr(buf.data, "\r\n\r\n")) break;
  }
  return buf.data;
}

static Value handle_request(Value handler, const char *request) {
  const char *line = request;
  const char *end = strchr(request, '\r');
  char *first = xstrndup(request, end ? (size_t)(end - request) : strlen(request));

  char method[32] = "GET";
  char path[1024] = "/";
  sscanf(first, "%31s %1023s", method, path);
  free(first);

  char *body = strstr(request, "\r\n\r\n");
  body = body ? body + 4 : (char *)"";

  Value pairs[6];
  pairs[0] = rt_string_lit("method");
  pairs[1] = rt_string_lit(method);
  pairs[2] = rt_string_lit("path");
  pairs[3] = rt_string_lit(path);
  pairs[4] = rt_string_lit("body");
  pairs[5] = rt_string_make(body, strlen(body));
  Value req = rt_dict_pairs(pairs, 3);

  Value args[1] = {req};
  Value result = rt_call(handler, args, 1);
  (void)line;
  return result;
}

static Value bi_http_server(int argc, Value *args) {
  if (argc != 2) rt_fatal("http_server() takes a port and a handler");
  int port = (int)(((int64_t)args[0]) >> 2);
  Value handler = args[1];

#ifdef _WIN32
  static int started = 0;
  if (!started) {
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    started = 1;
  }
#endif

  PyrelSocket listener = socket(AF_INET, SOCK_STREAM, 0);
  if (listener == PYREL_BAD_SOCKET) rt_fatal("cannot create server socket");
  int reuse = 1;
  setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse, sizeof(reuse));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons((unsigned short)port);
  if (bind(listener, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close_socket(listener);
    rt_fatal("cannot bind port %d", port);
  }
  if (listen(listener, 16) != 0) {
    close_socket(listener);
    rt_fatal("cannot listen on port %d", port);
  }

  for (;;) {
    PyrelSocket client = accept(listener, NULL, NULL);
    if (client == PYREL_BAD_SOCKET) continue;
    char *request = read_request(client);
    Value response = handle_request(handler, request);
    char *text = rt_to_cstr(response);
    Str out;
    str_init(&out);
    str_printf(&out, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n", strlen(text));
    str_puts(&out, "Content-Type: text/plain; charset=utf-8\r\nConnection: close\r\n\r\n");
    str_puts(&out, text);
    send_all(client, out.data, out.len);
    free(out.data);
    free(text);
    free(request);
    close_socket(client);
  }
  return PYREL_NONE;
}

void server_install(void) {
  rt_global_set("http_server", rt_builtin("http_server", bi_http_server));
}
