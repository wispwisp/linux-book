/*
 * ext4walk: read an ext4 image file the way the kernel does, without the kernel.
 *
 *   ext4walk IMAGE          superblock and block group descriptors
 *   ext4walk IMAGE PATH     resolve PATH from the root inode, show the inode
 *                           and its extent tree
 *
 * Only what the chapter needs is supported: extents, 64-bit group
 * descriptors, linear and hashed directories (read linearly), fast symlinks.
 */
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fd;
static uint32_t bsize;              /* block size in bytes */
static uint32_t ipg;                /* inodes per group */
static uint32_t isize;              /* on-disk inode size */
static uint32_t descsz;             /* group descriptor size */
static uint32_t ngroups;

static uint16_t le16(const void *p) { uint16_t v; memcpy(&v, p, 2); return le16toh(v); }
static uint32_t le32(const void *p) { uint32_t v; memcpy(&v, p, 4); return le32toh(v); }

static void readat(void *buf, size_t len, uint64_t off)
{
	if (pread(fd, buf, len, off) != (ssize_t)len) {
		perror("pread");
		exit(1);
	}
}

static void readblock(void *buf, uint64_t blk) { readat(buf, bsize, blk * bsize); }

// ANCHOR: super
/* Offsets inside struct ext4_super_block (fs/ext4/ext4.h) */
#define SB_INODES_COUNT     0x00
#define SB_BLOCKS_COUNT_LO  0x04
#define SB_FREE_BLOCKS_LO   0x0C
#define SB_FREE_INODES      0x10
#define SB_FIRST_DATA_BLOCK 0x14
#define SB_LOG_BLOCK_SIZE   0x18
#define SB_BLOCKS_PER_GROUP 0x20
#define SB_INODES_PER_GROUP 0x28
#define SB_MAGIC            0x38
#define SB_INODE_SIZE       0x58
#define SB_FEATURE_INCOMPAT 0x60
#define SB_JOURNAL_INUM     0xE0
#define SB_DESC_SIZE        0xFE
#define SB_BLOCKS_COUNT_HI  0x150
#define INCOMPAT_64BIT      0x80

static void read_super(int verbose)
{
	unsigned char sb[1024];

	readat(sb, sizeof(sb), 1024);         /* always at byte 1024 */
	if (le16(sb + SB_MAGIC) != 0xEF53) {
		fprintf(stderr, "not an ext2/3/4 image\n");
		exit(1);
	}
	bsize = 1024u << le32(sb + SB_LOG_BLOCK_SIZE);
	ipg = le32(sb + SB_INODES_PER_GROUP);
	isize = le16(sb + SB_INODE_SIZE);
	descsz = (le32(sb + SB_FEATURE_INCOMPAT) & INCOMPAT_64BIT) ?
		 le16(sb + SB_DESC_SIZE) : 32;
	uint64_t blocks = le32(sb + SB_BLOCKS_COUNT_LO);
	if (descsz > 32)
		blocks |= (uint64_t)le32(sb + SB_BLOCKS_COUNT_HI) << 32;
	uint32_t bpg = le32(sb + SB_BLOCKS_PER_GROUP);
	uint32_t first = le32(sb + SB_FIRST_DATA_BLOCK);
	ngroups = (blocks - first + bpg - 1) / bpg;

	if (!verbose)
		return;
	printf("magic 0x%04X, block size %u, inode size %u, descriptor size %u\n",
	       le16(sb + SB_MAGIC), bsize, isize, descsz);
	printf("blocks %llu (free %u), inodes %u (free %u)\n",
	       (unsigned long long)blocks, le32(sb + SB_FREE_BLOCKS_LO),
	       le32(sb + SB_INODES_COUNT), le32(sb + SB_FREE_INODES));
	printf("%u groups: %u blocks and %u inodes per group, journal inode %u\n",
	       ngroups, bpg, ipg, le32(sb + SB_JOURNAL_INUM));
}
// ANCHOR_END: super

// ANCHOR: gdt
/* The descriptor table starts in the block after the superblock */
static void group_desc(uint32_t g, uint64_t *bbitmap, uint64_t *ibitmap,
		       uint64_t *itable, uint32_t *free_blocks, uint32_t *free_inodes)
{
	unsigned char d[64] = { 0 };
	uint64_t gdt = (bsize == 1024 ? 2 : 1) * (uint64_t)bsize;

	readat(d, descsz, gdt + (uint64_t)g * descsz);
	*bbitmap = le32(d + 0x00);
	*ibitmap = le32(d + 0x04);
	*itable = le32(d + 0x08);
	*free_blocks = le16(d + 0x0C);
	*free_inodes = le16(d + 0x0E);
	if (descsz >= 64) {                    /* the _hi halves */
		*bbitmap |= (uint64_t)le32(d + 0x20) << 32;
		*ibitmap |= (uint64_t)le32(d + 0x24) << 32;
		*itable |= (uint64_t)le32(d + 0x28) << 32;
		*free_blocks |= (uint32_t)le16(d + 0x2C) << 16;
		*free_inodes |= (uint32_t)le16(d + 0x2E) << 16;
	}
}
// ANCHOR_END: gdt

// ANCHOR: inode
/* Inode numbers start at 1; inode N lives in group (N-1)/ipg */
static void read_inode(uint32_t ino, unsigned char *raw, int verbose)
{
	uint64_t bb, ib, it;
	uint32_t fb, fi;
	uint32_t group = (ino - 1) / ipg;
	uint32_t index = (ino - 1) % ipg;

	group_desc(group, &bb, &ib, &it, &fb, &fi);
	uint64_t off = it * bsize + (uint64_t)index * isize;
	readat(raw, isize, off);
	if (verbose)
		printf("inode %u: group %u, index %u, table block %llu, byte offset %llu\n",
		       ino, group, index, (unsigned long long)it,
		       (unsigned long long)off);
}
// ANCHOR_END: inode

#define I_MODE        0x00
#define I_SIZE_LO     0x04
#define I_LINKS       0x1A
#define I_BLOCKS_LO   0x1C
#define I_FLAGS       0x20
#define I_BLOCK       0x28              /* 60 bytes: i_block[15] */
#define I_SIZE_HI     0x6C
#define EXTENTS_FL    0x80000
#define INDEX_FL      0x1000

static uint64_t inode_size(const unsigned char *raw)
{
	return le32(raw + I_SIZE_LO) | (uint64_t)le32(raw + I_SIZE_HI) << 32;
}

// ANCHOR: extents
/*
 * Walk an extent tree node (in the inode or in a block).  If want is not
 * NULL, return the physical block for logical block *want instead of printing.
 */
static uint64_t walk_extents(const unsigned char *node, int level, const uint32_t *want)
{
	uint16_t magic = le16(node), entries = le16(node + 2);
	uint16_t max = le16(node + 4), depth = le16(node + 6);

	if (magic != 0xF30A) {
		fprintf(stderr, "bad extent header magic 0x%04x\n", magic);
		exit(1);
	}
	if (!want)
		printf("%*sheader: entries %u, max %u, depth %u\n",
		       level * 2, "", entries, max, depth);
	for (unsigned i = 0; i < entries; i++) {
		const unsigned char *e = node + 12 + 12 * i;
		uint32_t lblk = le32(e);
		if (depth > 0) {                   /* struct ext4_extent_idx */
			uint64_t leaf = le32(e + 4) | (uint64_t)le16(e + 8) << 32;
			if (!want)
				printf("%*sindex: logical %u.. -> node in block %llu\n",
				       level * 2, "", lblk, (unsigned long long)leaf);
			if (want && (i + 1 < entries && *want >= le32(e + 12)))
				continue;
			unsigned char *blk = malloc(bsize);
			readblock(blk, leaf);
			uint64_t r = walk_extents(blk, level + 1, want);
			free(blk);
			if (want)
				return r;
		} else {                           /* struct ext4_extent */
			uint16_t len = le16(e + 4);
			int unwritten = len > 32768;
			if (unwritten)
				len -= 32768;
			uint64_t start = le32(e + 8) | (uint64_t)le16(e + 6) << 32;
			if (want) {
				if (*want >= lblk && *want < lblk + len)
					return start + (*want - lblk);
				continue;
			}
			printf("%*sextent: logical %u-%u -> physical %llu-%llu (%u blocks%s)\n",
			       level * 2, "", lblk, lblk + len - 1,
			       (unsigned long long)start,
			       (unsigned long long)(start + len - 1), len,
			       unwritten ? ", unwritten" : "");
		}
	}
	return 0;                                  /* a hole */
}
// ANCHOR_END: extents

// ANCHOR: dir
/* Look name up in directory inode dir; print every entry we step over */
static uint32_t dir_lookup(const unsigned char *dir, const char *name, int verbose)
{
	uint64_t size = inode_size(dir);
	unsigned char *blk = malloc(bsize);
	uint32_t found = 0;

	for (uint32_t l = 0; (uint64_t)l * bsize < size && !found; l++) {
		uint64_t phys = walk_extents(dir + I_BLOCK, 0, &l);
		if (!phys)
			continue;
		readblock(blk, phys);
		unsigned seen = 0, skipped = 0;
		for (uint32_t off = 0; off < bsize; ) {   /* struct ext4_dir_entry_2 */
			uint32_t ino = le32(blk + off);
			uint16_t rec_len = le16(blk + off + 4);
			uint8_t name_len = blk[off + 6];
			uint8_t type = blk[off + 7];
			if (rec_len < 8)
				break;
			if (ino == 0) {
				skipped++;             /* free space or an htree node */
			} else if (type != 0xDE) {      /* 0xDE: checksum tail */
				seen++;
				if (name_len == strlen(name) &&
				    memcmp(blk + off + 8, name, name_len) == 0) {
					found = ino;
					if (verbose)
						printf("  block %u (phys %llu) +%u: ino %u rec_len %u"
						       " name_len %u type %u \"%.*s\"\n", l,
						       (unsigned long long)phys, off, ino,
						       rec_len, name_len, type, name_len,
						       (char *)blk + off + 8);
					break;
				}
			}
			off += rec_len;
		}
		if (verbose && !found)
			printf("  block %u (phys %llu): %u entries, %u empty, no \"%s\"\n",
			       l, (unsigned long long)phys, seen, skipped, name);
	}
	free(blk);
	return found;
}
// ANCHOR_END: dir

static void show_inode(uint32_t ino, const unsigned char *raw)
{
	uint16_t mode = le16(raw + I_MODE);
	uint32_t flags = le32(raw + I_FLAGS);

	printf("mode %06o, links %u, size %llu, i_blocks %u (512-byte units), flags 0x%x\n",
	       mode, le16(raw + I_LINKS), (unsigned long long)inode_size(raw),
	       le32(raw + I_BLOCKS_LO), flags);
	if (S_ISLNK(mode) && inode_size(raw) < 60) {
		printf("fast symlink, target stored in i_block: \"%.*s\"\n",
		       (int)inode_size(raw), (const char *)raw + I_BLOCK);
		return;
	}
	if (flags & EXTENTS_FL) {
		printf("extent tree of inode %u:\n", ino);
		walk_extents(raw + I_BLOCK, 1, NULL);
	}
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s IMAGE [PATH]\n", argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDONLY);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	read_super(argc == 2);
	unsigned char *raw = malloc(isize);

	if (argc == 2) {
		for (uint32_t g = 0; g < ngroups; g++) {
			uint64_t bb, ib, it;
			uint32_t fb, fi;
			group_desc(g, &bb, &ib, &it, &fb, &fi);
			printf("group %u: block bitmap %llu, inode bitmap %llu, inode table %llu,"
			       " free %u blocks %u inodes\n", g, (unsigned long long)bb,
			       (unsigned long long)ib, (unsigned long long)it, fb, fi);
		}
		return 0;
	}

	// ANCHOR: walk
	uint32_t ino = 2;                          /* the root directory */
	char *path = strdup(argv[2]), *save = NULL;
	read_inode(ino, raw, 0);
	for (char *c = strtok_r(path, "/", &save); c; c = strtok_r(NULL, "/", &save)) {
		if (!S_ISDIR(le16(raw + I_MODE))) {
			fprintf(stderr, "%s: %s\n", c, strerror(ENOTDIR));
			return 1;
		}
		printf("lookup \"%s\" in inode %u\n", c, ino);
		ino = dir_lookup(raw, c, 1);
		if (!ino) {
			fprintf(stderr, "%s: %s\n", c, strerror(ENOENT));
			return 1;
		}
		read_inode(ino, raw, 0);
	}
	// ANCHOR_END: walk
	read_inode(ino, raw, 1);
	show_inode(ino, raw);
	return 0;
}
