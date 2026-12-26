// SPDX-License-Identifier: GPL-2.0
// skbdemo: build an sk_buff by hand the way a protocol stack does on transmit
// (reserve headroom, put payload, push headers) and on receive (pull headers),
// printing head/data/tail/end offsets after every step. Then clone it and show
// that the clone shares the data buffer.
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/udp.h>

// Offsets are relative to skb->head; headroom = data, tailroom = end - tail.
static void show(const char *step, const struct sk_buff *skb)
{
	unsigned int data = skb->data - skb->head;
	unsigned int tail = skb_tail_pointer(skb) - skb->head;

	pr_info("skbdemo: %-18s data=%-3u len=%-3u tail=%-3u end=%u truesize=%u\n",
		step, data, skb->len, tail, skb_end_offset(skb), skb->truesize);
}

static int __init skbdemo_init(void)
{
	struct sk_buff *skb, *clone;
	const unsigned int payload = 100;

	// ANCHOR: build
	skb = alloc_skb(256, GFP_KERNEL);
	if (!skb)
		return -ENOMEM;
	show("alloc_skb(256)", skb);

	skb_reserve(skb, 64);			// room for all headers below
	show("skb_reserve(64)", skb);

	memset(skb_put(skb, payload), 'x', payload);	// application data
	show("skb_put(100)", skb);

	skb_push(skb, sizeof(struct udphdr));	// UDP header, 8 bytes
	skb_reset_transport_header(skb);
	show("skb_push(udphdr)", skb);

	skb_push(skb, sizeof(struct iphdr));	// IPv4 header, 20 bytes
	skb_reset_network_header(skb);
	show("skb_push(iphdr)", skb);

	skb_push(skb, ETH_HLEN);		// Ethernet header, 14 bytes
	skb_reset_mac_header(skb);
	show("skb_push(ethhdr)", skb);

	// Receive side: each layer strips its header with skb_pull().
	skb_pull(skb, ETH_HLEN);
	show("skb_pull(ETH_HLEN)", skb);
	// ANCHOR_END: build

	// ANCHOR: clone
	clone = skb_clone(skb, GFP_KERNEL);
	if (clone) {
		pr_info("skbdemo: clone: same head=%d cloned=%d dataref=%d\n",
			clone->head == skb->head, skb_cloned(skb),
			atomic_read(&skb_shinfo(skb)->dataref));
		kfree_skb(clone);
	}
	pr_info("skbdemo: after kfree_skb(clone): cloned=%d dataref=%d\n",
		skb_cloned(skb), atomic_read(&skb_shinfo(skb)->dataref));
	// ANCHOR_END: clone

	kfree_skb(skb);
	return 0;
}

static void __exit skbdemo_exit(void)
{
}

module_init(skbdemo_init);
module_exit(skbdemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("sk_buff pointer arithmetic demo");
