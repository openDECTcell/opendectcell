// SPDX-License-Identifier: GPL-2.0-or-later
/* Compare both directions of G.722 mode 1 with externally supplied G.191 STL
 * speech files. Each codeword is stored as a 16-bit little-endian word. */
#include "../src/libopendectcell/dect_g722.h"

#include <stdio.h>
#include <stdlib.h>

static int16_t pcm_le(const uint8_t *p)
{
	int v = p[0] + 256 * p[1];

	return (int16_t)(v >= 32768 ? v - 65536 : v);
}

static int compare(FILE *input, FILE *codes, FILE *output)
{
	struct dect_g722_state enc, dec;
	size_t n, enc_errors = 0, dec_errors = 0;
	uint8_t in[4], word[2], out[4], encoded;
	int16_t pcm[2], decoded[2];

	dect_g722_init(&enc);
	dect_g722_init(&dec);
	for (n = 0; n < 48768; n++) {
		if (fread(in, 1, sizeof(in), input) != sizeof(in) ||
		    fread(word, 1, sizeof(word), codes) != sizeof(word) ||
		    fread(out, 1, sizeof(out), output) != sizeof(out) || word[1]) {
			fprintf(stderr, "Invalid STL speech data at codeword %zu\n", n);
			return EXIT_FAILURE;
		}
		pcm[0] = pcm_le(in);
		pcm[1] = pcm_le(in + 2);
		if (dect_g722_encode(&enc, pcm, 2, &encoded) != 1 ||
		    dect_g722_decode(&dec, word, 1, decoded) != 2) {
			fprintf(stderr, "Unexpected codec output length at %zu\n", n);
			return EXIT_FAILURE;
		}
		enc_errors += (encoded != word[0]);
		dec_errors += (decoded[0] != pcm_le(out));
		dec_errors += (decoded[1] != pcm_le(out + 2));
	}
	if (fgetc(input) != EOF || fgetc(codes) != EOF || fgetc(output) != EOF ||
	    ferror(input) || ferror(codes) || ferror(output)) {
		fputs("Unexpected trailing data or error reading STL speech files\n", stderr);
		return EXIT_FAILURE;
	}
	printf("STL speech: %zu/%zu encoded octets and %zu/%zu decoded samples differ\n",
	       enc_errors, n, dec_errors, 2 * n);
	return enc_errors || dec_errors ? EXIT_FAILURE : EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
	FILE *files[3];
	int count = 0, result = EXIT_FAILURE;

	if (argc != 4) {
		fprintf(stderr, "Usage: %s inpsp.bin codspw.cod outsp1.bin\n", argv[0]);
		return EXIT_FAILURE;
	}
	for (; count < 3; count++) {
		files[count] = fopen(argv[count + 1], "rb");
		if (!files[count]) {
			perror(argv[count + 1]);
			break;
		}
	}
	if (count == 3)
		result = compare(files[0], files[1], files[2]);
	while (count > 0)
		fclose(files[--count]);
	return result;
}
