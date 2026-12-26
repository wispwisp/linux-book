/* rpmhdr: walk the structure of an .rpm file: lead, signature header,
 * main header and payload. Usage:
 *   rpmhdr FILE            print every header entry
 *   rpmhdr FILE payload    copy the (compressed) payload to stdout */
#include <arpa/inet.h>		/* ntohl, ntohs: RPM is big-endian */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ANCHOR: structs
struct lead {			/* 96 bytes, legacy, mostly ignored today */
	unsigned char magic[4];	/* ed ab ee db */
	unsigned char major, minor;
	uint16_t type;		/* 0 binary, 1 source */
	uint16_t archnum;
	char name[66];		/* NEVR, truncated */
	uint16_t osnum;
	uint16_t signature_type;	/* 5: a signature header follows */
	char reserved[16];
};

struct hdr_intro {		/* 16 bytes before every header */
	unsigned char magic[3];	/* 8e ad e8 */
	unsigned char version;	/* 01 */
	unsigned char reserved[4];
	uint32_t nindex;	/* number of index entries */
	uint32_t hsize;		/* size of the data store in bytes */
};

struct entry {			/* index entry, 16 bytes */
	uint32_t tag;		/* what: RPMTAG_NAME = 1000, ... */
	uint32_t type;		/* how to read the data */
	uint32_t offset;	/* where in the data store */
	uint32_t count;		/* how many values */
};
// ANCHOR_END: structs

enum { NUL, CHAR, INT8, INT16, INT32, INT64, STRING, BIN, STRING_ARRAY, I18NSTRING };
static const char *types[] = { "NULL", "CHAR", "INT8", "INT16", "INT32", "INT64",
	"STRING", "BIN", "STRING_ARRAY", "I18NSTRING" };

/* Tags found in our packages (names as in rpm's rpmtag.h, without
 * the RPMTAG_ / RPMSIGTAG_ prefix). */
static const char *tagname(uint32_t tag, int sig)
{
	static const struct { uint32_t tag; const char *name; } sigtags[] = {
		{ 62, "HEADERSIGNATURES" }, { 268, "RSA" }, { 273, "SHA256" },
		{ 278, "OPENPGP" }, { 279, "SHA3_256" }, { 999, "RESERVED" },
	}, tags[] = {
		{ 63, "HEADERIMMUTABLE" }, { 100, "HEADERI18NTABLE" },
		{ 1000, "NAME" }, { 1001, "VERSION" }, { 1002, "RELEASE" },
		{ 1003, "EPOCH" }, { 1004, "SUMMARY" }, { 1005, "DESCRIPTION" },
		{ 1006, "BUILDTIME" }, { 1007, "BUILDHOST" }, { 1014, "LICENSE" },
		{ 1016, "GROUP" }, { 1020, "URL" }, { 1021, "OS" }, { 1022, "ARCH" },
		{ 1023, "PREIN" }, { 1024, "POSTIN" }, { 1025, "PREUN" },
		{ 1026, "POSTUN" }, { 1030, "FILEMODES" }, { 1033, "FILERDEVS" },
		{ 1034, "FILEMTIMES" }, { 1035, "FILEDIGESTS" },
		{ 1036, "FILELINKTOS" }, { 1037, "FILEFLAGS" },
		{ 1039, "FILEUSERNAME" }, { 1040, "FILEGROUPNAME" },
		{ 1044, "SOURCERPM" }, { 1045, "FILEVERIFYFLAGS" },
		{ 1047, "PROVIDENAME" }, { 1048, "REQUIREFLAGS" },
		{ 1049, "REQUIRENAME" }, { 1050, "REQUIREVERSION" },
		{ 1064, "RPMVERSION" }, { 1080, "CHANGELOGTIME" },
		{ 1081, "CHANGELOGNAME" }, { 1082, "CHANGELOGTEXT" },
		{ 1085, "PREINPROG" }, { 1086, "POSTINPROG" },
		{ 1087, "PREUNPROG" }, { 1088, "POSTUNPROG" }, { 1094, "COOKIE" },
		{ 1095, "FILEDEVICES" }, { 1096, "FILEINODES" },
		{ 1097, "FILELANGS" }, { 1112, "PROVIDEFLAGS" },
		{ 1113, "PROVIDEVERSION" }, { 1116, "DIRINDEXES" },
		{ 1117, "BASENAMES" }, { 1118, "DIRNAMES" }, { 1122, "OPTFLAGS" },
		{ 1124, "PAYLOADFORMAT" }, { 1125, "PAYLOADCOMPRESSOR" },
		{ 1126, "PAYLOADFLAGS" }, { 1132, "PLATFORM" },
		{ 1140, "FILECOLORS" }, { 1143, "FILEDEPENDSX" },
		{ 1144, "FILEDEPENDSN" }, { 1145, "DEPENDSDICT" },
		{ 5008, "LONGFILESIZES" }, { 5009, "LONGSIZE" },
		{ 5011, "FILEDIGESTALGO" }, { 5062, "ENCODING" },
		{ 5092, "PAYLOADSHA256" }, { 5097, "PAYLOADSHA256ALT" },
		{ 5112, "PAYLOADSIZE" }, { 5113, "PAYLOADSIZEALT" },
		{ 5114, "RPMFORMAT" }, { 5115, "FILEMIMEINDEX" },
		{ 5116, "MIMEDICT" }, { 5120, "SOURCENEVR" },
		{ 5121, "PAYLOADSHA512" }, { 5122, "PAYLOADSHA512ALT" },
		{ 5123, "PAYLOADSHA3_256" }, { 5124, "PAYLOADSHA3_256ALT" },
	};
	size_t i;

	if (sig) {
		for (i = 0; i < sizeof(sigtags) / sizeof(sigtags[0]); i++)
			if (sigtags[i].tag == tag)
				return sigtags[i].name;
	} else {
		for (i = 0; i < sizeof(tags) / sizeof(tags[0]); i++)
			if (tags[i].tag == tag)
				return tags[i].name;
	}
	return "?";
}

/* Print a short form of the value: first string, first number or size. */
static void value(const struct entry *e, const char *store, uint32_t hsize)
{
	const char *p = store + e->offset;

	if (e->offset >= hsize) {
		printf("(bad offset)");
		return;
	}
	switch (e->type) {
	case STRING: case STRING_ARRAY: case I18NSTRING: {
		char s[48];

		snprintf(s, sizeof(s), "%s", p);
		s[strcspn(s, "\n")] = '\0';
		printf("\"%s\"%s", s, strlen(p) >= sizeof(s) || strchr(p, '\n') ? "..." : "");
		break;
	}
	case INT16:
		printf("%u", ntohs(*(const uint16_t *)p));
		break;
	case INT32:
		printf("%u", ntohl(*(const uint32_t *)p));
		break;
	case INT64:
		printf("%llu", (unsigned long long)ntohl(*(const uint32_t *)p) << 32 |
		       ntohl(*(const uint32_t *)(p + 4)));
		break;
	default:
		printf("<%u bytes>", e->count);
	}
}

// ANCHOR: read_header
/* Read one header at the current position; return the bytes it took. */
static long read_header(FILE *f, int sig, int print)
{
	struct hdr_intro in;
	struct entry *ix;
	char *store;
	uint32_t n, hsize;

	if (fread(&in, sizeof(in), 1, f) != 1 || memcmp(in.magic, "\x8e\xad\xe8", 3)) {
		fprintf(stderr, "bad header magic\n");
		exit(1);
	}
	n = ntohl(in.nindex);
	hsize = ntohl(in.hsize);
	ix = malloc(n * sizeof(*ix));
	store = malloc(hsize + 1);
	if (fread(ix, sizeof(*ix), n, f) != n || fread(store, 1, hsize, f) != hsize)
		exit(1);
	store[hsize] = '\0';
	if (print)
		printf("%s header: %u entries, %u bytes of data\n",
		       sig ? "signature" : "main", n, hsize);
	for (uint32_t i = 0; print && i < n; i++) {
		struct entry e = { ntohl(ix[i].tag), ntohl(ix[i].type),
				   ntohl(ix[i].offset), ntohl(ix[i].count) };

		printf("  %5u %-18s %-12s %3u  ", e.tag, tagname(e.tag, sig),
		       e.type < 10 ? types[e.type] : "?", e.count);
		value(&e, store, hsize);
		putchar('\n');
	}
	free(ix);
	free(store);
	return sizeof(in) + (long)n * sizeof(struct entry) + hsize;
}
// ANCHOR_END: read_header

int main(int argc, char **argv)
{
	int dump = argc == 3 && strcmp(argv[2], "payload") == 0;
	struct lead l;
	long sigsize;
	FILE *f;

	if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
		fprintf(stderr, "usage: rpmhdr FILE [payload]\n");
		return 2;
	}
	// ANCHOR: main
	if (fread(&l, sizeof(l), 1, f) != 1 || memcmp(l.magic, "\xed\xab\xee\xdb", 4)) {
		fprintf(stderr, "%s: not an rpm file\n", argv[1]);
		return 1;
	}
	if (!dump)
		printf("lead: format %u.%u, %s, name \"%.66s\", signature type %u\n",
		       l.major, l.minor, ntohs(l.type) ? "source" : "binary",
		       l.name, ntohs(l.signature_type));
	sigsize = read_header(f, 1, !dump);
	/* the signature header is padded to a multiple of 8 bytes */
	fseek(f, (8 - sigsize % 8) % 8, SEEK_CUR);
	read_header(f, 0, !dump);
	// ANCHOR_END: main
	if (dump) {
		char buf[65536];
		size_t n;

		while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
			fwrite(buf, 1, n, stdout);
	} else {
		unsigned char m[4] = { 0 };
		long off = ftell(f);

		if (fread(m, 1, 4, f) < 4)
			return 1;
		printf("payload at offset %ld, starts with %02x %02x %02x %02x\n",
		       off, m[0], m[1], m[2], m[3]);
	}
	return 0;
}
