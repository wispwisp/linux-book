// SPDX-License-Identifier: GPL-2.0
// nfcount: a netfilter hook in NF_INET_LOCAL_IN of the initial network
// namespace. It counts IPv4 packets delivered to local sockets by protocol
// and, if drop_port is set, drops UDP datagrams to that port with NF_DROP.
// Counters are shown in /proc/nfcount.
#include <linux/atomic.h>
#include <linux/ip.h>
#include <linux/module.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/udp.h>
#include <net/ip.h>
#include <net/net_namespace.h>

static int drop_port;
module_param(drop_port, int, 0644);
MODULE_PARM_DESC(drop_port, "Drop incoming UDP datagrams to this port (0 = off)");

static atomic64_t n_tcp, n_udp, n_icmp, n_other, n_dropped;

// ANCHOR: hook
static unsigned int nfcount_hook(void *priv, struct sk_buff *skb,
				 const struct nf_hook_state *state)
{
	const struct iphdr *iph = ip_hdr(skb);
	int port = READ_ONCE(drop_port);

	switch (iph->protocol) {
	case IPPROTO_TCP:
		atomic64_inc(&n_tcp);
		break;
	case IPPROTO_UDP:
		atomic64_inc(&n_udp);
		// The IP header is already validated by ip_rcv_core();
		// make sure the UDP header is in the linear part.
		if (port && pskb_may_pull(skb, ip_hdrlen(skb) + sizeof(struct udphdr))) {
			const struct udphdr *uh;

			iph = ip_hdr(skb);
			uh = (const struct udphdr *)((const u8 *)iph + ip_hdrlen(skb));
			if (ntohs(uh->dest) == port) {
				atomic64_inc(&n_dropped);
				return NF_DROP;
			}
		}
		break;
	case IPPROTO_ICMP:
		atomic64_inc(&n_icmp);
		break;
	default:
		atomic64_inc(&n_other);
	}
	return NF_ACCEPT;
}

static const struct nf_hook_ops nfcount_ops = {
	.hook     = nfcount_hook,
	.pf       = NFPROTO_IPV4,
	.hooknum  = NF_INET_LOCAL_IN,
	.priority = NF_IP_PRI_FILTER + 1,	// right after the filter tables
};
// ANCHOR_END: hook

static int nfcount_show(struct seq_file *m, void *v)
{
	seq_printf(m, "tcp %lld\nudp %lld\nicmp %lld\nother %lld\ndropped %lld\n",
		   atomic64_read(&n_tcp), atomic64_read(&n_udp),
		   atomic64_read(&n_icmp), atomic64_read(&n_other),
		   atomic64_read(&n_dropped));
	return 0;
}

static int __init nfcount_init(void)
{
	int err;

	if (!proc_create_single("nfcount", 0444, NULL, nfcount_show))
		return -ENOMEM;
	err = nf_register_net_hook(&init_net, &nfcount_ops);
	if (err)
		remove_proc_entry("nfcount", NULL);
	return err;
}

static void __exit nfcount_exit(void)
{
	nf_unregister_net_hook(&init_net, &nfcount_ops);
	remove_proc_entry("nfcount", NULL);
}

module_init(nfcount_init);
module_exit(nfcount_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Count IPv4 packets in NF_INET_LOCAL_IN");
