/*
ExoQuant v0.7 (modified for thread-safety, slab allocation, and cross-platform C compatibility)

Copyright (c) 2004 Dennis Ranke

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

#ifndef __EXOQUANT_H
#define __EXOQUANT_H

#ifdef __cplusplus
extern "C" {
#endif

/* type definitions */
typedef double exq_float;

typedef struct _exq_color
{
	exq_float r, g, b, a;
} exq_color;

typedef struct _exq_histogram
{
	exq_color				color;
	unsigned char			ored, ogreen, oblue, oalpha;
	int						palIndex;
	exq_color				ditherScale;
	int						ditherIndex[4];
	int						num;
	struct _exq_histogram	*pNext;
	struct _exq_histogram	*pNextInHash;
} exq_histogram;

typedef struct _exq_node
{
	exq_color				dir, avg;
	exq_float				vdif;
	exq_float				err;
	int						num;
	exq_histogram			*pHistogram;
	exq_histogram			*pSplit;
} exq_node;

#define EXQ_HASH_BITS			16
#define EXQ_HASH_SIZE			(1 << (EXQ_HASH_BITS))
#define EXQ_HIST_CHUNK_SIZE		4096

typedef struct _exq_hist_chunk
{
	exq_histogram			items[EXQ_HIST_CHUNK_SIZE];
	int						used;
	struct _exq_hist_chunk	*pNext;
} exq_hist_chunk;

typedef struct _exq_data
{
	exq_histogram			*pHash[EXQ_HASH_SIZE];
	exq_node				node[256];
	exq_hist_chunk			*pChunks;
	int						numColors;
	int						numBitsPerChannel;
	int						optimized;
	int						transparency;
	int						failed;
} exq_data;

/* interface */

exq_data			*exq_init(void);
void				exq_no_transparency(exq_data *pExq);
void				exq_set_bits_per_channel(exq_data *pExq, int bits);
void				exq_free(exq_data *pExq);
void				exq_feed(exq_data *pExq, const unsigned char *pData,
							 int nPixels);
void				exq_quantize(exq_data *pExq, int nColors);
void				exq_quantize_hq(exq_data *pExq, int nColors);
void				exq_quantize_ex(exq_data *pExq, int nColors, int hq);
exq_float			exq_get_mean_error(exq_data *pExq);
void				exq_get_palette(exq_data *pExq, unsigned char *pPal,
									int nColors);
void				exq_set_palette(exq_data *pExq, const unsigned char *pPal,
									int nColors);
void				exq_map_image(exq_data *pExq, int nPixels,
								  const unsigned char *pIn, unsigned char *pOut);
void				exq_map_image_ordered(exq_data *pExq, int width,
										  int height, const unsigned char *pIn,
										  unsigned char *pOut);
void				exq_map_image_ordered_offset(exq_data *pExq, int width,
												 int height, int offsetX, int offsetY,
												 const unsigned char *pIn,
												 unsigned char *pOut);
void				exq_map_image_random(exq_data *pExq, int nPixels,
										 const unsigned char *pIn, unsigned char *pOut);

/* internal functions */

void				exq_map_image_dither(exq_data *pExq, int width,
										 int height, int offsetX, int offsetY,
										 const unsigned char *pIn,
										 unsigned char *pOut, int ordered);

void				exq_sum_node(exq_node *pNode);
void				exq_optimize_palette(exq_data *pExq, int iter);

unsigned char		exq_find_nearest_color(exq_data *pExq, const exq_color *pColor);
exq_histogram		*exq_find_histogram(exq_data *pExq, const unsigned char *pCol);

#ifdef __cplusplus
}
#endif

#endif /* __EXOQUANT_H */
