/* List network interfaces by asking the kernel over rtnetlink (what `ip link` does). */
#include <linux/if.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
	// ANCHOR: request
	int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
	struct {
		struct nlmsghdr nh;
		struct ifinfomsg ifi;
	} req = {
		.nh = {
			.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifinfomsg)),
			.nlmsg_type = RTM_GETLINK,
			.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP,
			.nlmsg_seq = 1,
		},
		.ifi = { .ifi_family = AF_UNSPEC },
	};

	if (fd < 0 || send(fd, &req, req.nh.nlmsg_len, 0) < 0)
		return 1;
	// ANCHOR_END: request

	// ANCHOR: reply
	static char buf[32768];
	for (;;) {
		ssize_t len = recv(fd, buf, sizeof(buf), 0);
		struct nlmsghdr *nh;

		if (len <= 0)
			return 1;
		for (nh = (struct nlmsghdr *)buf; NLMSG_OK(nh, len); nh = NLMSG_NEXT(nh, len)) {
			if (nh->nlmsg_type == NLMSG_DONE) {
				close(fd);
				return 0;
			}
			if (nh->nlmsg_type == NLMSG_ERROR)
				return 1;
			/* One RTM_NEWLINK message per interface: fixed header + attributes. */
			struct ifinfomsg *ifi = NLMSG_DATA(nh);
			struct rtattr *rta = IFLA_RTA(ifi);
			int alen = IFLA_PAYLOAD(nh);
			const char *name = "?";
			unsigned mtu = 0;

			for (; RTA_OK(rta, alen); rta = RTA_NEXT(rta, alen)) {
				if (rta->rta_type == IFLA_IFNAME)
					name = RTA_DATA(rta);
				else if (rta->rta_type == IFLA_MTU)
					mtu = *(unsigned *)RTA_DATA(rta);
			}
			printf("%d: %-6s mtu %-6u %s\n", ifi->ifi_index, name, mtu,
			       (ifi->ifi_flags & IFF_UP) ? "UP" : "DOWN");
		}
	}
	// ANCHOR_END: reply
}
