#include "http.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
static int http_socket_close(SOCKET s) { return closesocket(s); }
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
static int http_socket_close(SOCKET s) { return close(s); }
#endif

typedef struct {
  char *host;
  char *port;
  char *path;
} Url;

static void parse_url(const char *url, Url *out) {
  const char *p = strstr(url, "http://");
  if (!p) rt_fatal("only http:// URLs are supported");
  p += 7;
  const char *slash = strchr(p, '/');
  const char *colon = strchr(p, ':');
  size_t hostlen = 0;
  if (slash) hostlen = (size_t)(slash - p);
  else if (colon) hostlen = (size_t)(colon - p);
  else hostlen = strlen(p);
  if (!hostlen) rt_fatal("invalid URL: missing host");
  out->host = xstrndup(p, hostlen);
  if (colon && (!slash || colon < slash)) {
    size_t n = slash ? (size_t)(slash - colon - 1) : strlen(colon + 1);
    out->port = xstrndup(colon + 1, n);
  } else {
    out->port = xstrdup("80");
  }
  out->path = xstrdup(slash ? slash : "/");
}

static void send_all(SOCKET s, const char *data, size_t n) {
  size_t sent = 0;
  while (sent < n) {
    int r = send(s, data + sent, (int)(n - sent), 0);
    if (r == SOCKET_ERROR) rt_fatal("HTTP send failed");
    sent += (size_t)r;
  }
}

static char *read_all(SOCKET s, size_t *out_len) {
  Str buf;
  str_init(&buf);
  char chunk[8192];
  for (;;) {
    int r = recv(s, chunk, sizeof(chunk), 0);
    if (r == SOCKET_ERROR) rt_fatal("HTTP receive failed");
    if (r == 0) break;
    str_write(&buf, chunk, (size_t)r);
  }
  if (out_len) *out_len = buf.len;
  return buf.data;
}

static char *decode_chunked(const char *src, size_t len) {
  Str out;
  str_init(&out);
  const char *p = src;
  size_t left = len;
  for (;;) {
    while (left && (*p == '\r' || *p == '\n')) { p++; left--; }
    if (!left) break;
    char *end = NULL;
    errno = 0;
    long n = strtol(p, &end, 16);
    if (end == p || n < 0 || errno == ERANGE) break;
    size_t used = (size_t)(end - p);
    if (used > left) break;
    p = end;
    left -= used;
    while (left && (*p == '\r' || *p == '\n')) { p++; left--; }
    if (n == 0 || (size_t)n > left) break;
    str_write(&out, p, (size_t)n);
    p += n;
    left -= (size_t)n;
  }
  return out.data;
}

static Value response_from_raw(char *response) {
  char *sep = strstr(response, "\r\n\r\n");
  if (!sep) {
    free(response);
    rt_fatal("malformed HTTP response");
  }
  char *payload = sep + 4;
  int status = 0;
  char *sp = strchr(response, ' ');
  if (sp) status = atoi(sp + 1);

  int chunked = 0;
  size_t headlen = (size_t)(sep - response);
  char *head = xstrndup(response, headlen);
  char *lower = xstrdup(head);
  for (char *q = lower; *q; q++) {
    if (*q >= 'A' && *q <= 'Z') *q = (char)(*q + 32);
  }
  if (strstr(lower, "transfer-encoding: chunked")) chunked = 1;
  free(lower);
  free(head);

  char *decoded = chunked
      ? decode_chunked(payload, strlen(response) - (size_t)(payload - response))
      : xstrdup(payload);
  Value result[2];
  result[0] = V_FROM_INT(status);
  result[1] = rt_string_make(decoded, strlen(decoded));
  free(decoded);
  free(response);
  return rt_list(result, 2);
}

static int shell_safe(const char *s) {
  if (!s) return 1;
  for (const char *p = s; *p; p++) {
    if (*p == '\n' || *p == '\r' || strchr(";&|$\\`()<>!\"'%^", *p)) return 0;
  }
  return 1;
}

static Value https_call(const char *method, const char *url, const char *body,
                        Value headers) {
  if (!shell_safe(method) || !shell_safe(url) || !shell_safe(body))
    rt_fatal("HTTPS arguments contain unsupported characters");
  Str cmd;
  str_init(&cmd);
  str_puts(&cmd, "curl -s -i -X ");
  str_printf(&cmd, "\"%s\" ", method);
  if (body && *body) {
    str_puts(&cmd, "-d \"");
    for (const char *p = body; *p; p++) {
      if (*p == '"') str_puts(&cmd, "\\\"");
      else str_putc(&cmd, *p);
    }
    str_puts(&cmd, "\" ");
  }
  if (V_IS_OBJ(headers) && ((Obj *)(uintptr_t)headers)->type == OBJ_LIST) {
    ListObj *hs = (ListObj *)(uintptr_t)headers;
    for (size_t i = 0; i < hs->len; i++) {
      char *h = rt_to_cstr(hs->items[i]);
      if (!shell_safe(h)) rt_fatal("HTTPS header contains unsupported characters");
      str_printf(&cmd, "-H \"%s\" ", h);
      free(h);
    }
  }
  str_printf(&cmd, "\"%s\"", url);

  FILE *pipe = popen(cmd.data, "r");
  if (!pipe) rt_fatal("cannot start curl for HTTPS request");
  Str out;
  str_init(&out);
  char buf[8192];
  size_t n = 0;
  while ((n = fread(buf, 1, sizeof(buf), pipe)) > 0) str_write(&out, buf, n);
  pclose(pipe);
  free(cmd.data);
  if (!out.len) rt_fatal("HTTPS request produced no response");
  return response_from_raw(out.data);
}

static Value http_call(const char *method, const char *url, const char *body,
                       Value headers) {
  if (!strncmp(url, "https://", 8)) return https_call(method, url, body, headers);
#ifdef _WIN32
  static int started = 0;
  if (!started) {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) rt_fatal("WSAStartup failed");
    started = 1;
  }
#endif
  Url u;
  parse_url(url, &u);

  struct addrinfo hints;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo *list = NULL;
  if (getaddrinfo(u.host, u.port, &hints, &list) != 0) {
    rt_fatal("cannot resolve host '%s'", u.host);
  }

  SOCKET sock = INVALID_SOCKET;
  for (struct addrinfo *it = list; it; it = it->ai_next) {
    sock = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
    if (sock == INVALID_SOCKET) continue;
    if (connect(sock, it->ai_addr, (int)it->ai_addrlen) == 0) break;
    http_socket_close(sock);
    sock = INVALID_SOCKET;
  }
  freeaddrinfo(list);
  if (sock == INVALID_SOCKET) rt_fatal("cannot connect to '%s'", u.host);

  Str req;
  str_init(&req);
  str_printf(&req, "%s %s HTTP/1.1\r\n", method, u.path);
  str_printf(&req, "Host: %s:%s\r\n", u.host, u.port);
  str_puts(&req, "User-Agent: pyrel/1.0\r\n");
  str_puts(&req, "Accept: */*\r\n");
  str_puts(&req, "Connection: close\r\n");
  if (body && *body) {
    str_puts(&req, "Content-Type: application/x-www-form-urlencoded\r\n");
    str_printf(&req, "Content-Length: %zu\r\n", strlen(body));
  }
  if (V_IS_OBJ(headers) && ((Obj *)(uintptr_t)headers)->type == OBJ_LIST) {
    ListObj *hs = (ListObj *)(uintptr_t)headers;
    for (size_t i = 0; i < hs->len; i++) {
      char *h = rt_to_cstr(hs->items[i]);
      str_puts(&req, h);
      str_puts(&req, "\r\n");
      free(h);
    }
  }
  str_puts(&req, "\r\n");
  if (body) str_puts(&req, body);

  send_all(sock, req.data, req.len);
  shutdown(sock, 1);

  size_t total = 0;
  char *response = read_all(sock, &total);
  http_socket_close(sock);

  Value result = response_from_raw(response);
  free(req.data);
  free(u.host);
  free(u.port);
  free(u.path);
  return result;
}

static Value bi_http_request(int argc, Value *args) {
  if (argc < 2 || argc > 4) {
    rt_fatal("http_request(method, url, body?, headers?)");
  }
  char *method = rt_to_cstr(args[0]);
  char *url = rt_to_cstr(args[1]);
  char *body = argc > 2 && args[2] != PYREL_NONE ? rt_to_cstr(args[2]) : xstrdup("");
  Value headers = argc > 3 ? args[3] : V_FROM_INT(0);
  Value r = http_call(method, url, body, headers);
  free(method);
  free(url);
  free(body);
  return r;
}

static Value bi_http_get(int argc, Value *args) {
  if (argc != 1) rt_fatal("http_get(url)");
  char *url = rt_to_cstr(args[0]);
  Value r = http_call("GET", url, "", V_FROM_INT(0));
  free(url);
  return ((ListObj *)(uintptr_t)r)->items[1];
}

static Value bi_http_post(int argc, Value *args) {
  if (argc != 2 && argc != 3) rt_fatal("http_post(url, body, headers?)");
  char *url = rt_to_cstr(args[0]);
  char *body = rt_to_cstr(args[1]);
  Value headers = argc > 2 ? args[2] : V_FROM_INT(0);
  Value r = http_call("POST", url, body, headers);
  free(url);
  free(body);
  return ((ListObj *)(uintptr_t)r)->items[1];
}

static Value bi_urlencode(int argc, Value *args) {
  if (argc != 1) rt_fatal("urlencode(value)");
  char *s = rt_to_cstr(args[0]);
  Str out;
  str_init(&out);
  for (char *p = s; *p; p++) {
    unsigned char c = (unsigned char)*p;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      str_putc(&out, (char)c);
    } else {
      str_printf(&out, "%%%02X", c);
    }
  }
  Value v = rt_string_make(out.data, out.len);
  free(out.data);
  free(s);
  return v;
}

void http_install(void) {
  rt_global_set("http_request", rt_builtin("http_request", bi_http_request));
  rt_global_set("http_get", rt_builtin("http_get", bi_http_get));
  rt_global_set("http_post", rt_builtin("http_post", bi_http_post));
  rt_global_set("urlencode", rt_builtin("urlencode", bi_urlencode));
}
