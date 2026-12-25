// SPDX-License-Identifier: GPL-2.0
/*
 * sbd.c - simple block device: a minimal blk-mq RAM disk.
 *
 * The data lives in one vmalloc() area. Every request is served right in
 * ->queue_rq(): copy each segment between the area and the bio pages,
 * then complete the request.
 *
 *   insmod sbd.ko size_mb=64 nr_hw_queues=2 queue_depth=64 trace=1
 */
#include <linux/module.h>
#include <linux/blkdev.h>
#include <linux/blk-mq.h>
#include <linux/vmalloc.h>
#include <linux/highmem.h>

static unsigned int size_mb = 64;
module_param(size_mb, uint, 0444);
MODULE_PARM_DESC(size_mb, "Disk size in MiB");

static unsigned int nr_hw_queues = 2;
module_param(nr_hw_queues, uint, 0444);
MODULE_PARM_DESC(nr_hw_queues, "Number of hardware queues");

static unsigned int queue_depth = 64;
module_param(queue_depth, uint, 0444);
MODULE_PARM_DESC(queue_depth, "Tags per hardware queue");

static bool trace;
module_param(trace, bool, 0644);
MODULE_PARM_DESC(trace, "Log every request to the kernel log");

struct sbd_dev {
	u8 *data;			/* backing storage */
	sector_t capacity;		/* in 512-byte sectors */
	struct blk_mq_tag_set tag_set;
	struct gendisk *disk;
};

static struct sbd_dev sbd;

// ANCHOR: queue_rq
static blk_status_t sbd_queue_rq(struct blk_mq_hw_ctx *hctx,
				 const struct blk_mq_queue_data *bd)
{
	struct request *rq = bd->rq;
	struct sbd_dev *dev = hctx->queue->queuedata;
	loff_t pos = (loff_t)blk_rq_pos(rq) << SECTOR_SHIFT;
	struct req_iterator iter;
	struct bio_vec bvec;

	blk_mq_start_request(rq);

	if (trace)
		pr_info("sbd: %s sector %llu len %u hctx %u tag %d cpu %d\n",
			req_op(rq) == REQ_OP_READ ? "READ " : "WRITE",
			(unsigned long long)blk_rq_pos(rq), blk_rq_bytes(rq),
			hctx->queue_num, rq->tag, raw_smp_processor_id());

	if (req_op(rq) != REQ_OP_READ && req_op(rq) != REQ_OP_WRITE) {
		blk_mq_end_request(rq, BLK_STS_NOTSUPP);
		return BLK_STS_OK;
	}
	if (pos + blk_rq_bytes(rq) > (loff_t)dev->capacity << SECTOR_SHIFT) {
		blk_mq_end_request(rq, BLK_STS_IOERR);
		return BLK_STS_OK;
	}

	/* Walk every segment of every bio in the request. */
	rq_for_each_segment(bvec, rq, iter) {
		void *buf = bvec_kmap_local(&bvec);

		if (req_op(rq) == REQ_OP_READ)
			memcpy(buf, dev->data + pos, bvec.bv_len);
		else
			memcpy(dev->data + pos, buf, bvec.bv_len);
		kunmap_local(buf);
		pos += bvec.bv_len;
	}

	blk_mq_end_request(rq, BLK_STS_OK);
	return BLK_STS_OK;
}
// ANCHOR_END: queue_rq

static const struct blk_mq_ops sbd_mq_ops = {
	.queue_rq = sbd_queue_rq,
};

static const struct block_device_operations sbd_fops = {
	.owner = THIS_MODULE,
};

// ANCHOR: init
static int __init sbd_init(void)
{
	struct queue_limits lim = {
		.logical_block_size	= 512,
		.physical_block_size	= 4096,
		.max_hw_sectors		= 256,	/* 128 KiB per request */
		.max_segments		= 32,
	};
	int ret;

	sbd.capacity = (sector_t)size_mb << (20 - SECTOR_SHIFT);
	sbd.data = vzalloc((size_t)size_mb << 20);
	if (!sbd.data)
		return -ENOMEM;

	sbd.tag_set.ops = &sbd_mq_ops;
	sbd.tag_set.nr_hw_queues = nr_hw_queues;
	sbd.tag_set.queue_depth = queue_depth;
	sbd.tag_set.numa_node = NUMA_NO_NODE;
	ret = blk_mq_alloc_tag_set(&sbd.tag_set);
	if (ret)
		goto out_free_data;

	sbd.disk = blk_mq_alloc_disk(&sbd.tag_set, &lim, &sbd);
	if (IS_ERR(sbd.disk)) {
		ret = PTR_ERR(sbd.disk);
		goto out_free_tags;
	}
	strscpy(sbd.disk->disk_name, "sbd0", DISK_NAME_LEN);
	sbd.disk->fops = &sbd_fops;
	sbd.disk->flags |= GENHD_FL_NO_PART;
	set_capacity(sbd.disk, sbd.capacity);

	ret = add_disk(sbd.disk);
	if (ret)
		goto out_put_disk;
	pr_info("sbd: %u MiB, %u hw queues, depth %u\n",
		size_mb, nr_hw_queues, queue_depth);
	return 0;

out_put_disk:
	put_disk(sbd.disk);
out_free_tags:
	blk_mq_free_tag_set(&sbd.tag_set);
out_free_data:
	vfree(sbd.data);
	return ret;
}
// ANCHOR_END: init

static void __exit sbd_exit(void)
{
	del_gendisk(sbd.disk);
	put_disk(sbd.disk);
	blk_mq_free_tag_set(&sbd.tag_set);
	vfree(sbd.data);
	pr_info("sbd: unloaded\n");
}

module_init(sbd_init);
module_exit(sbd_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Minimal blk-mq RAM disk for the block layer chapter");
