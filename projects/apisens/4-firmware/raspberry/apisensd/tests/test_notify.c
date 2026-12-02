/* U-11 (F10, RNF-01): systemd notifications. Without $NOTIFY_SOCKET nothing
 * is sent; with a path or an abstract "@name" socket the exact message
 * arrives; bad values are refused without crashing.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "apisens/notify.h"
#include "minitest.h"

static int listen_on(const char *name, bool abstract)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
	size_t n = strlen(name);
	socklen_t len;

	memcpy(a.sun_path + (abstract ? 1 : 0), name, n);
	len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
	if (fd >= 0 && bind(fd, (struct sockaddr *)&a, len) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static void expect(int fd, const char *msg)
{
	char buf[128];
	ssize_t n = recv(fd, buf, sizeof(buf) - 1, MSG_DONTWAIT);

	CHECK(n > 0);
	if (n > 0) {
		buf[n] = '\0';
		CHECK_STR(buf, msg);
	}
}

TEST(no_socket_is_a_noop)
{
	unsetenv("NOTIFY_SOCKET");
	CHECK_EQ_INT(ap_notify("READY=1"), 0);
	setenv("NOTIFY_SOCKET", "", 1);
	CHECK_EQ_INT(ap_notify("READY=1"), 0);
}

TEST(path_socket)
{
	char path[] = "/tmp/apisens_u11_XXXXXX";
	int tmp = mkstemp(path), fd;

	close(tmp);
	unlink(path);
	fd = listen_on(path, false);
	CHECK(fd >= 0);
	setenv("NOTIFY_SOCKET", path, 1);
	CHECK_EQ_INT(ap_notify("READY=1\nSTATUS=leyendo"), 1);
	expect(fd, "READY=1\nSTATUS=leyendo");
	CHECK_EQ_INT(ap_notify("WATCHDOG=1"), 1);
	expect(fd, "WATCHDOG=1");
	close(fd);
	unlink(path);
	CHECK_EQ_INT(ap_notify("WATCHDOG=1"), -1); /* nobody listening */
}

TEST(abstract_socket)
{
	char name[64];
	int fd;

	snprintf(name, sizeof(name), "apisens_u11_%d", (int)getpid());
	fd = listen_on(name, true);
	CHECK(fd >= 0);
	{
		char env[70];

		snprintf(env, sizeof(env), "@%s", name);
		setenv("NOTIFY_SOCKET", env, 1);
	}
	CHECK_EQ_INT(ap_notify("STOPPING=1"), 1);
	expect(fd, "STOPPING=1");
	close(fd);
}

TEST(bad_values)
{
	setenv("NOTIFY_SOCKET", "relative/path", 1);
	CHECK_EQ_INT(ap_notify("READY=1"), -1);
	setenv("NOTIFY_SOCKET", "/tmp/x", 1);
	CHECK_EQ_INT(ap_notify(NULL), -1);
	{
		char longp[200];

		memset(longp, 'a', sizeof(longp) - 1);
		longp[0] = '/';
		longp[sizeof(longp) - 1] = '\0';
		setenv("NOTIFY_SOCKET", longp, 1);
		CHECK_EQ_INT(ap_notify("READY=1"), -1);
	}
	unsetenv("NOTIFY_SOCKET");
}

int main(void)
{
	printf("U-11 notify (watchdog de systemd)\n");
	RUN(no_socket_is_a_noop);
	RUN(path_socket);
	RUN(abstract_socket);
	RUN(bad_values);
	return MT_REPORT("U-11");
}
