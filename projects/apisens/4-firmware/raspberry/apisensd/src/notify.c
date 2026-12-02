#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "apisens/notify.h"

int ap_notify(const char *msg)
{
	const char *path = getenv("NOTIFY_SOCKET");
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	size_t n;
	socklen_t len;
	int fd;
	ssize_t w;

	if (path == NULL || path[0] == '\0') {
		return 0;
	}
	if (msg == NULL || (path[0] != '/' && path[0] != '@')) {
		return -1;
	}
	n = strlen(path);
	if (n >= sizeof(a.sun_path)) {
		return -1;
	}
	memcpy(a.sun_path, path, n);
	if (path[0] == '@') {
		a.sun_path[0] = '\0'; /* abstract socket */
	}
	len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + (path[0] == '/' ? 1 : 0));
	fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		return -1;
	}
	w = sendto(fd, msg, strlen(msg), MSG_NOSIGNAL, (struct sockaddr *)&a, len);
	close(fd);
	return w == (ssize_t)strlen(msg) ? 1 : -1;
}
