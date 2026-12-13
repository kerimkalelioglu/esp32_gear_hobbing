#pragma once

#include <assert.h>
#include <limits.h>
#include <setjmp.h>
#include <stddef.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <float.h>

namespace stencil::gfx::detail {

/*
 * type
 */
typedef signed long RasterFixed;
typedef signed int RasterInt;
typedef unsigned int RasterUInt;
typedef signed long RasterLong;
typedef unsigned long RasterULong;
typedef signed short RasterShort;
typedef unsigned char RasterByte;
typedef unsigned char RasterBool;
typedef int RasterError;
typedef signed long RasterPos;

typedef struct RasterVector_ {
	RasterPos x;
	RasterPos y;
} RasterVector;

/*
 * math
 */
typedef RasterFixed RasterAngle;

RasterLong RasterMulFix(RasterLong a, RasterLong b);
RasterLong RasterMulDiv(RasterLong a, RasterLong b, RasterLong c);
RasterLong RasterDivFix(RasterLong a, RasterLong b);
RasterFixed RasterSin(RasterAngle angle);
RasterFixed RasterCos(RasterAngle angle);
RasterFixed RasterTan(RasterAngle angle);
RasterAngle RasterAtan2(RasterFixed x, RasterFixed y);
RasterAngle RasterAngle_Diff(RasterAngle angle1, RasterAngle angle2);
void RasterVector_Unit(RasterVector *vec, RasterAngle angle);
void RasterVector_Rotate(RasterVector *vec, RasterAngle angle);
RasterFixed RasterVector_Length(RasterVector *vec);
void RasterVector_Polarize(RasterVector *vec, RasterFixed *length, RasterAngle *angle);
void RasterVector_From_Polar(RasterVector *vec, RasterFixed length, RasterAngle angle);

/*
 * raster
 */
typedef struct RasterBBox_ {
	RasterPos xMin, yMin;
	RasterPos xMax, yMax;
} RasterBBox;

typedef struct RasterOutline_ {
	int n_contours;
	int n_points;
	RasterVector * points;
	char * tags;
	int * contours;
	char * contours_flag;
	int flags;
} RasterOutline;

#define RasterOUTLINE_NONE				0x0
#define RasterOUTLINE_OWNER			0x1
#define RasterOUTLINE_EVEN_ODD_FILL	0x2
#define RasterOUTLINE_REVERSE_FILL		0x4
#define RasterCURVE_TAG(flag)			(flag & 3)
#define RasterCURVE_TAG_ON      		1
#define RasterCURVE_TAG_CONIC			0
#define RasterCURVE_TAG_CUBIC			2
#define RasterCurve_Tag_On				RasterCURVE_TAG_ON
#define RasterCurve_Tag_Conic			RasterCURVE_TAG_CONIC
#define RasterCurve_Tag_Cubic			RasterCURVE_TAG_CUBIC

typedef struct RasterSpan_ {
	int x;
	int len;
	int y;
	unsigned char coverage;
} RasterSpan;

typedef void (*RasterSpanFunc)(int count, const RasterSpan * spans, void * user);
#define RasterRaster_Span_Func  RasterSpanFunc

#define RasterRASTER_FLAG_DEFAULT  0x0
#define RasterRASTER_FLAG_AA       0x1
#define RasterRASTER_FLAG_DIRECT   0x2
#define RasterRASTER_FLAG_CLIP     0x4

typedef struct RasterRaster_Params_ {
	const void * source;
	int flags;
	RasterSpanFunc gray_spans;
	void * user;
	RasterBBox clip_box;
} RasterRaster_Params;

RasterError RasterOutline_Check(RasterOutline * outline);
void RasterOutline_Get_CBox(const RasterOutline * outline, RasterBBox * acbox);
void RasterRaster_Render(const RasterRaster_Params * params);

/*
 * stroker
 */
typedef struct RasterStrokerRec_ * RasterStroker;

typedef enum RasterStroker_LineJoin_ {
	RasterSTROKER_LINEJOIN_ROUND = 0,
	RasterSTROKER_LINEJOIN_BEVEL = 1,
	RasterSTROKER_LINEJOIN_MITER_VARIABLE = 2,
	RasterSTROKER_LINEJOIN_MITER = RasterSTROKER_LINEJOIN_MITER_VARIABLE,
	RasterSTROKER_LINEJOIN_MITER_FIXED = 3,
} RasterStroker_LineJoin;

typedef enum RasterStroker_LineCap_ {
	RasterSTROKER_LINECAP_BUTT = 0,
	RasterSTROKER_LINECAP_ROUND = 1,
	RasterSTROKER_LINECAP_SQUARE = 2,
} RasterStroker_LineCap;

typedef enum RasterStrokerBorder_ {
	RasterSTROKER_BORDER_LEFT = 0,
	RasterSTROKER_BORDER_RIGHT = 1,
} RasterStrokerBorder;

RasterError RasterStroker_New(RasterStroker * astroker);
void RasterStroker_Set(RasterStroker stroker, RasterFixed radius, RasterStroker_LineCap line_cap, RasterStroker_LineJoin line_join, RasterFixed miter_limit);
RasterError RasterStroker_ParseOutline(RasterStroker stroker, const RasterOutline * outline);
RasterError RasterStroker_GetCounts(RasterStroker stroker, RasterUInt * anum_points, RasterUInt * anum_contours);
void RasterStroker_Export(RasterStroker stroker, RasterOutline * outline);
void RasterStroker_Done(RasterStroker stroker);

}  // namespace stencil::gfx::detail


