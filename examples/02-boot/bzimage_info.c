// Parse the header of an x86 bzImage: the PE stub for UEFI and the
// Linux boot protocol setup_header for classic boot loaders.
#include <asm/bootparam.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *payload_kind(const uint8_t *p)
{
	if (p[0] == 0x1f && p[1] == 0x8b)
		return "gzip";
	if (!memcmp(p, "\xfd" "7zXZ", 5))
		return "xz";
	if (!memcmp(p, "\x28\xb5\x2f\xfd", 4))
		return "zstd";
	if (!memcmp(p, "\x02\x21\x4c\x18", 4))
		return "lz4";
	if (p[0] == 0x7f && !memcmp(p + 1, "ELF", 3))
		return "uncompressed ELF";
	return "unknown";
}

int main(int argc, char *argv[])
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s bzImage [payload-out]\n", argv[0]);
		return 2;
	}
	int fd = open(argv[1], O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) < 0) {
		perror(argv[1]);
		return 1;
	}
	const uint8_t *img = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (img == MAP_FAILED) {
		perror("mmap");
		return 1;
	}

	// ANCHOR: pe
	// Offset 0: the "MZ" signature of a DOS/PE executable (the EFI stub).
	// Offset 0x3c holds the file offset of the "PE\0\0" header.
	uint32_t pe_off = *(const uint32_t *)(img + 0x3c);
	printf("file size           %ld bytes\n", (long)st.st_size);
	printf("MZ signature        %s\n", memcmp(img, "MZ", 2) ? "no" : "yes");
	if (!memcmp(img + pe_off, "PE\0\0", 4)) {
		const uint8_t *coff = img + pe_off + 4;
		uint16_t nsect = *(const uint16_t *)(coff + 2);
		uint16_t optsz = *(const uint16_t *)(coff + 16);
		const uint8_t *opt = coff + 20;
		printf("PE header at        0x%x, machine 0x%x, %u sections\n",
		       pe_off, *(const uint16_t *)coff, nsect);
		printf("PE entry point      0x%x (EFI stub)\n",
		       *(const uint32_t *)(opt + 16));
		const uint8_t *sec = opt + optsz;
		for (int i = 0; i < nsect; i++, sec += 40)
			printf("  section %-8.8s  vaddr 0x%08x size 0x%08x\n", sec,
			       *(const uint32_t *)(sec + 12), *(const uint32_t *)(sec + 8));
	}
	// ANCHOR_END: pe

	// ANCHOR: hdr
	// The boot protocol header lives at 0x1f1, inside struct boot_params.
	const struct setup_header *h = (const void *)(img + 0x1f1);
	if (h->header != 0x53726448) {	// "HdrS"
		fprintf(stderr, "no HdrS signature: not a bzImage\n");
		return 1;
	}
	unsigned setup_sects = h->setup_sects ? h->setup_sects : 4;
	size_t pm_off = (setup_sects + 1) * 512;	// protected-mode code

	printf("boot protocol       %u.%02u\n", h->version >> 8, h->version & 0xff);
	printf("kernel version      %s\n", (const char *)img + 0x200 + h->kernel_version);
	printf("boot_flag           0x%04x\n", h->boot_flag);
	printf("setup_sects         %u (real-mode setup: %zu bytes)\n",
	       setup_sects, pm_off);
	printf("loadflags           0x%02x%s\n", h->loadflags,
	       h->loadflags & LOADED_HIGH ? " LOADED_HIGH" : "");
	printf("xloadflags          0x%04x%s%s%s\n", h->xloadflags,
	       h->xloadflags & XLF_KERNEL_64 ? " KERNEL_64" : "",
	       h->xloadflags & XLF_CAN_BE_LOADED_ABOVE_4G ? " ABOVE_4G" : "",
	       h->xloadflags & XLF_EFI_HANDOVER_64 ? " EFI_HANDOVER_64" : "");
	printf("relocatable         %u, kernel_alignment 0x%x\n",
	       h->relocatable_kernel, h->kernel_alignment);
	printf("pref_address        0x%llx\n", (unsigned long long)h->pref_address);
	printf("init_size           0x%x (%u MiB)\n", h->init_size, h->init_size >> 20);
	printf("cmdline_size        %u\n", h->cmdline_size);
	printf("initrd_addr_max     0x%x\n", h->initrd_addr_max);
	// ANCHOR_END: hdr

	// ANCHOR: payload
	// payload_offset is counted from the start of the protected-mode code.
	const uint8_t *payload = img + pm_off + h->payload_offset;
	printf("protected-mode code at file offset 0x%zx\n", pm_off);
	printf("payload             offset 0x%x, length 0x%x, %s\n",
	       h->payload_offset, h->payload_length, payload_kind(payload));
	// ANCHOR_END: payload

	if (argc > 2) {
		FILE *out = fopen(argv[2], "w");
		if (!out || fwrite(payload, 1, h->payload_length, out) != h->payload_length) {
			perror(argv[2]);
			return 1;
		}
		fclose(out);
		printf("payload written to  %s\n", argv[2]);
	}
	return 0;
}
