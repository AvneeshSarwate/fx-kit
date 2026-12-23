// The horn's colour by angle, lifted from ../../upstream/setbfree/b_whirl/whirl.c (initTables):
//
//   Copyright (C) 2003-2004 Fredrik Kilander <fk@dsv.su.se>
//   Copyright (C) 2008-2018 Robin Gareus <robin@gareus.org>
//   Copyright (C) 2010 Ken Restivo <ken@restivo.org>
//   Copyright (C) 2012 Will Panther <pantherb@setbfree.org>
//   GPL-2.0-or-later
#pragma once
#include <cmath>

namespace rotary {
constexpr int kAngles = 1 << 14;
constexpr int kAngleMask = kAngles - 1;

struct Colour { float b[5]; };

inline void ipolate(Colour* table, double degrees, double level, int partial, double* ipx, double* ipy) {
  double d = *ipx;
  while (d < 0.0) d += 360.0;
  const int from = int(d * double(kAngles) / 360.0);
  *ipx = degrees;
  double e = *ipx;
  while (e < d) e += 360.0;
  const int to = int(e * double(kAngles) / 360.0);
  const double range = double(to - from);
  for (int i = from; i <= to; ++i) {
    const double x = double(i - from);
    table[i & kAngleMask].b[partial] = float(*ipy + (x / range) * (level - *ipy));
  }
  *ipy = level;
}

inline void makeColours(Colour* table) {
  double ipx = 0, ipy = 0;
#define ipolmark(degrees, level) { ipx = degrees; ipy = level; }
#define ipoldraw(degrees, level, partial) ipolate(table, degrees, level, partial, &ipx, &ipy)
	/* Horn angle-dependent impulse response coefficents.
	 *
	 * These were derived from 'Doppler simulation and the leslie',
	 * Julius Smith, Stefania Serafin, Jonathan Abel, David Berners,
	 * Proc. of the 5th Conference on Digital Audio Effects (DAFx-02),
	 * Hamburg, Germany, September 26-28, 2002.
	 * In this article figure 8 depicts the 'First 5 principal components
	 * weighted by their corresponding singular values'. I have been unable
	 * to clearly understand what this means, but anyway ploughed ahead
	 * interpreted the components as impulse response coefficients. The
	 * figure plots the five components as horizontal wavy lines, where
	 * the x axis is the angle and the y axis is relative to each component.
	 * So, the following code consists of 'drawing' instructions that simply
	 * 'paints' a copy of each line as interpreted from the figure, from
	 * left (-180 degrees) to right (180 degrees). The points between the
	 * given coordinates are linearly interpolated and inserted into the
	 * bfw matrix. Then (below) we normalise the lot to unit gain.
	 */
	ipolmark (-180.0, 1.052);
	ipoldraw (-166.4,  .881, 0);
	ipoldraw (-150.5,  .881, 0);
	ipoldraw (-135.3,  .881, 0);
	ipoldraw (-122.4,  .792, 0);
	ipoldraw (-106.5,  .792, 0);
	ipoldraw ( -91.2,  .836, 0);
	ipoldraw ( -75.8,  .881, 0);
	ipoldraw ( -59.4,  .851, 0);
	ipoldraw ( -44.7,  .941, 0);
	ipoldraw ( -30.0, 1.298, 0);
	ipoldraw ( -14.7, 2.119, 0);
	ipoldraw (   0.0, 2.820, 0);
	ipoldraw (  15.6, 2.313, 0);
	ipoldraw (  30.0, 1.492, 0);
	ipoldraw (  44.7,  .926, 0);
	ipoldraw (  60.0,  .836, 0);
	ipoldraw (  74.7,  .866, 0);
	ipoldraw (  90.6,  .792, 0);
	ipoldraw ( 100.0,  .777, 0);
	ipoldraw ( 105.0,  .777, 0);
	ipoldraw ( 120.0,  .836, 0);
	ipoldraw ( 135.3,  .836, 0);
	ipoldraw ( 150.0,  .881, 0);
	ipoldraw ( 164.5,  .874, 0);
	ipoldraw ( 180.0, 1.052, 0);

	ipolmark (-180.0, -0.07);
	ipoldraw (-150.0,  0.10, 1);
	ipoldraw (-135.0, -0.10, 1);
	ipoldraw (-122.2,  0.16, 1);
	ipoldraw (-105.0,  0.15, 1);
	ipoldraw ( -91.2,  0.37, 1);
	ipoldraw ( -75.3,  0.32, 1);
	ipoldraw ( -60.1,  0.39, 1);
	ipoldraw ( -44.5,  0.70, 1);
	ipoldraw ( -30.0,  0.53, 1);
	ipoldraw ( -12.0, -0.40, 1);
	ipoldraw (   0.0, -0.81, 1);
	ipoldraw (   2.7, -0.77, 1);
	ipoldraw (  15.0, -0.52, 1);
	ipoldraw (  33.1,  0.38, 1);
	ipoldraw (  43.7,  0.68, 1);
	ipoldraw (  57.7,  0.49, 1);
	ipoldraw (  74.1,  0.19, 1);
	ipoldraw (  89.4,  0.33, 1);
	ipoldraw ( 105.0,  0.03, 1);
	ipoldraw ( 120.0,  0.12, 1);
	ipoldraw ( 134.0, -0.13, 1);
	ipoldraw ( 153.3,  0.08, 1);
	ipoldraw ( 180.0, -0.07, 1);

	ipolmark (-180.0,  0.40);
	ipoldraw (-165.0,  0.20, 2);
	ipoldraw (-150.0,  0.48, 2);
	ipoldraw (-135.0,  0.27, 2);
	ipoldraw (-121.2,  0.22, 2);
	ipoldraw ( -89.2,  0.30, 2);
	ipoldraw ( -69.2,  0.22, 2);
	ipoldraw ( -58.0,  0.11, 2);
	ipoldraw ( -40.2, -0.43, 2);
	ipoldraw ( -29.0, -0.53, 2);
	ipoldraw ( -15.6, -0.43, 2);
	ipoldraw (   0.0,  0.00, 2);
	ipoldraw (  14.3, -0.44, 2);
	ipoldraw (  30.3, -0.60, 2);
	ipoldraw (  60.3,  0.11, 2);
	ipoldraw (  74.9,  0.32, 2);
	ipoldraw (  91.5,  0.23, 2);
	ipoldraw ( 104.9,  0.32, 2);
	ipoldraw ( 121.7,  0.19, 2);
	ipoldraw ( 135.0,  0.27, 2);
	ipoldraw ( 150.0,  0.45, 2);
	ipoldraw ( 165.0,  0.20, 2);
	ipoldraw ( 180.0,  0.40, 2);

	ipolmark (-180.0, -0.08);
	ipoldraw (-165.2, -0.19, 3);
	ipoldraw (-150.0,  0.00, 3);
	ipoldraw (-133.9, -0.20, 3);
	ipoldraw (-120.0, -0.15, 3);
	ipoldraw (-106.0,  0.09, 3);
	ipoldraw ( -89.3, -0.15, 3);
	ipoldraw ( -76.3,  0.00, 3);
	ipoldraw ( -60.3,  0.29, 3);
	ipoldraw ( -44.6, -0.02, 3);
	ipoldraw ( -15.6, -0.22, 3);
	ipoldraw (   0.0,  0.24, 3);
	ipoldraw (  14.5,  0.11, 3);
	ipoldraw (  30.1, -0.10, 3);
	ipoldraw (  44.6,  0.17, 3);
	ipoldraw (  60.4,  0.22, 3);
	ipoldraw (  75.9,  0.16, 3);
	ipoldraw (  90.4, -0.05, 3);
	ipoldraw ( 104.9,  0.07, 3);
	ipoldraw ( 122.8, -0.07, 3);
	ipoldraw ( 136.2, -0.07, 3);
	ipoldraw ( 150.0,  0.08, 3);
	ipoldraw ( 165.0, -0.19, 3);
	ipoldraw ( 180.0, -0.08, 3);

	ipolmark (-180.0,  0.13);
	ipoldraw (-165.2,  0.00, 4);
	ipoldraw (-150.0,  0.17, 4);
	ipoldraw (-135.2, -0.20, 4);
	ipoldraw (-120.5,  0.00, 4);
	ipoldraw (-105.0,  0.00, 4);
	ipoldraw ( -90.0,  0.04, 4);
	ipoldraw ( -75.0, -0.09, 4);
	ipoldraw ( -60.3, -0.14, 4);
	ipoldraw ( -45.0,  0.16, 4);
	ipoldraw ( -15.6,  0.00, 4);
	ipoldraw (   0.0,  0.22, 4);
	ipoldraw (  15.6, -0.21, 4);
	ipoldraw (  30.1, -0.09, 4);
	ipoldraw (  45.0,  0.10, 4);
	ipoldraw (  60.3, -0.07, 4);
	ipoldraw (  74.8, -0.15, 4);
	ipoldraw (  90.4, -0.03, 4);
	ipoldraw ( 104.9, -0.14, 4);
	ipoldraw ( 120.5,  0.00, 4);
	ipoldraw ( 135.2, -0.26, 4);
	ipoldraw ( 150.0,  0.16, 4);
	ipoldraw ( 165.0, -0.02, 4);
	ipoldraw ( 180.0,  0.13, 4);

#undef ipolmark
#undef ipoldraw

  /* Compute the normalisation factor */
  double sum = 0;
  for (int i = 0; i < kAngles; ++i) {
    double colsum = 0;
    for (float b : table[i].b) colsum += std::fabs(b);
    if (sum < colsum) sum = colsum;
  }
  for (int i = 0; i < kAngles; ++i) for (float& b : table[i].b) b = float(b * (1.0 / sum));
}
}  // namespace rotary
