#ifndef ZIGMA_MAP_LIMITS_H
#define ZIGMA_MAP_LIMITS_H

/* Match validated native map dimensions. Previews retain one pixel per cell;
 * the response buffer includes two hex digits per cell plus JSON metadata. */
#define ZIGMA_MAP_MAX_SIDE 2048u
#define ZIGMA_MAP_MAX_CELLS 1000000u
#define ZIGMA_MAP_PREVIEW_CAP (2u * ZIGMA_MAP_MAX_CELLS + 65536u)

#endif
