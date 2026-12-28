// Port of Accelerad src/rt/optix_shader_common.h, optix_double.h, optix_shader_ray.h to OptiX 9.1.
// Copyright (c) Nathaniel Jones, Massachusetts Institute of Technology.
// Distributed under the original terms in notices/Accelerad.txt.
#pragma once
/*
 *  optix_double.h - declaration for operations on double vectors on GPUs.
 */

#ifndef OPTIX_DOUBLE_HEADER
#define OPTIX_DOUBLE_HEADER

__forceinline__ RT_HOSTDEVICE double3 make_double3(const double d)
{
	double3 t; t.x = d; t.y = d; t.z = d; return t;
}

__forceinline__ RT_HOSTDEVICE double3 make_double3(const float3& f)
{
	double3 t; t.x = f.x; t.y = f.y; t.z = f.z; return t;
}

__forceinline__ RT_HOSTDEVICE double4 make_double4(const double d)
{
	double4 t; t.x = d; t.y = d; t.z = d; t.w = d; return t;
}

__forceinline__ RT_HOSTDEVICE double4 make_double4(const double3& d)
{
	double4 t; t.x = d.x; t.y = d.y; t.z = d.z; t.w = 0.0f; return t;
}

__forceinline__ RT_HOSTDEVICE double3 operator*(const double3& d, const float3& f)
{
	double3 t; t.x = d.x * f.x; t.y = d.y * f.y; t.z = d.z * f.z; return t;
}

__forceinline__ RT_HOSTDEVICE void operator*=(double3& d, const float& f)
{
	d.x *= f; d.y *= f; d.z *= f;
}

__forceinline__ RT_HOSTDEVICE void operator*=(double3& d, const float3& f)
{
	d.x *= f.x; d.y *= f.y; d.z *= f.z;
}

__forceinline__ RT_HOSTDEVICE void operator+=(double4& a, const double4& b)
{
	a.x += b.x; a.y += b.y; a.z += b.z; a.w += b.w;
}

#endif /* OPTIX_DOUBLE_HEADER */

/*
 *  optix_shader_common.h - shader routines for ray tracing on GPUs.
 */

#ifdef CONTRIB_DOUBLE

#endif

/* OptiX method declaration in the style of RT_PROGRAM */

#ifndef FTINY
#define  FTINY		(1e-6f)
#endif

#ifndef AVGREFL
#define  AVGREFL	0.5f	/* assumed average reflectance */
#endif

// A large world-space ray epsilon lets adjacent faces disappear at
// corners. Use a small coordinate-scaled tolerance with on-plane hits.
#define RAY_START (1.907348633e-6f)

#define AMBIENT_RAY_LENGTH	(1e-2f)

/* estimate of Fresnel function */
#define FRESNE(ci)	(expf(-5.85f*(ci)) - 0.00287989916f)
#define FRESTHRESH	0.017999f	/* minimum specularity for approx. */

/* view types from view.h */
#define  VT_PER		'v'		/* perspective */
#define  VT_PAR		'l'		/* parallel */
#define  VT_ANG		'a'		/* angular fisheye */
#define  VT_HEM		'h'		/* hemispherical fisheye */
#define  VT_PLS		's'		/* planispheric fisheye */
#define  VT_CYL		'c'		/* cylindrical panorama */

#ifdef CONTRIB_DOUBLE
typedef double3 contrib3;
typedef double4 contrib4;
#define make_contrib3(...) make_double3(__VA_ARGS__)
#define make_contrib4(...) make_double4(__VA_ARGS__)
#else
typedef float3 contrib3;
typedef float4 contrib4;
#define make_contrib3(...) make_float3(__VA_ARGS__)
#define make_contrib4(...) make_float4(__VA_ARGS__)
#endif

#ifdef __CUDACC__
RT_METHOD void checkFinite( const float2& v );
RT_METHOD void checkFinite( const float3& v );
RT_METHOD int isnan( const float2& v );
RT_METHOD int isnan( const float3& v );
RT_METHOD int isinf( const float2& v );
RT_METHOD int isinf( const float3& v );
RT_METHOD int isfinite( const float2& v );
RT_METHOD int isfinite( const float3& v );
RT_METHOD float2 sqrtf( const float2& v );
RT_METHOD float3 sqrtf( const float3& v );
RT_METHOD float3 cross_direction( const float3& v );
RT_METHOD float3 getperpendicular( const float3& v );
RT_METHOD float ray_start( const float3& hit, const float& t );
RT_METHOD float ray_start( const float3& hit, const float3& dir, const float3& normal, const float& t );
RT_METHOD float bright(const float3& rgb);
RT_METHOD void SDsquare2disk( float2& ds, const float& seedx, const float& seedy );
RT_METHOD float3 exceptionToFloat3( const unsigned int& code );
RT_METHOD float4 exceptionToFloat4( const unsigned int& code );

/* Throw exception if any vector elements are NaN or infinte. */
RT_METHOD void checkFinite( const float2& v )
{
	if (isfinite(v)) return;
	nx_report(isnan(v)?RT_EXCEPTION_NAN:RT_EXCEPTION_INF);
}

/* Throw exception if any vector elements are NaN or infinte. */
RT_METHOD void checkFinite( const float3& v )
{
	if (isfinite(v)) return;
	nx_report(isnan(v)?RT_EXCEPTION_NAN:RT_EXCEPTION_INF);
}

/* Test if any vector elements are NaN. */
RT_METHOD int isnan( const float2& v )
{
	return isnan(v.x) || isnan(v.y);
}

/* Test if any vector elements are NaN. */
RT_METHOD int isnan( const float3& v )
{
	return isnan(v.x) || isnan(v.y) || isnan(v.z);
}

/* Test if any vector elements are infinite. */
RT_METHOD int isinf( const float2& v )
{
	return isinf(v.x) || isinf(v.y);
}

/* Test if any vector elements are infinite. */
RT_METHOD int isinf( const float3& v )
{
	return isinf(v.x) || isinf(v.y) || isinf(v.z);
}

/* Test if all vector elements are finite. */
RT_METHOD int isfinite( const float2& v )
{
	return isfinite(v.x) && isfinite(v.y);
}

/* Test if all vector elements are finite. */
RT_METHOD int isfinite( const float3& v )
{
	return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/* Element-wise square root. */
RT_METHOD float2 sqrtf( const float2& v )
{
	return make_float2(sqrtf(v.x), sqrtf(v.y));
}

/* Element-wise square root. */
RT_METHOD float3 sqrtf( const float3& v )
{
	return make_float3(sqrtf(v.x), sqrtf(v.y), sqrtf(v.z));
}

/* Create a normal vector near orthogonal to the given vector. */
RT_METHOD float3 cross_direction( const float3& v )
{
	if ( v.x < 0.6f && v.x > -0.6f )
		return make_float3( 1.0f, 0.0f, 0.0f );
	if ( v.y < 0.6f && v.y > -0.6f )
		return make_float3( 0.0f, 1.0f, 0.0f );
	return make_float3( 0.0f, 0.0f, 1.0f );
}

/* Choose deterministic perpedicular direction */
RT_METHOD float3 getperpendicular( const float3& v )
{
	return normalize(cross(cross_direction(v), v));
}

/* Determine a safe starting value for ray t normal to surface. */
RT_METHOD float ray_start( const float3& hit, const float& t )
{
	return t * fmaxf( 1.0f, length( hit ) );
}

/* Determine a safe starting value for ray t at any angle to surface. */
RT_METHOD float ray_start( const float3& hit, const float3& dir, const float3& normal, const float& t )
{
	return t * fmaxf( 1.0f, length( hit ) / fmaxf(1e-6f,fabsf( dot( dir, normal ) )) );
}

/* Determine the CIE brightness of a color. */
RT_METHOD float bright(const float3& rgb)
{
	return dot(rgb, params.opt.CIE_rgbf);
}

/* Map a [0,1]^2 square to a unit radius disk */
RT_METHOD void SDsquare2disk( float2& ds, const float& seedx, const float& seedy )
{
	float phi, r;
	const float a = 2.0f * seedx - 1.0f;   /* (a,b) is now on [-1,1]^2 */
	const float b = 2.0f * seedy - 1.0f;

	if (a > -b) {		/* region 1 or 2 */
		if (a > b) {	/* region 1, also |a| > |b| */
			r = a;
			phi = M_PI_4f * (b/a);
		} else {		/* region 2, also |b| > |a| */
			r = b;
			phi = M_PI_4f * (2.0f - (a/b));
		}
	} else {			/* region 3 or 4 */
		if (a < b) {	/* region 3, also |a| >= |b|, a != 0 */
			r = -a;
			phi = M_PI_4f * (4.0f + (b/a));
		} else {		/* region 4, |b| >= |a|, but a==0 and b==0 could occur. */
			r = -b;
			if (b != 0.0f)
				phi = M_PI_4f * (6.0f - (a/b));
			else
				phi = 0.0f;
		}
	}
	r *= 0.999999f;	/* prophylactic against MS sin()/cos() impl. */
	ds.x = r * cosf(phi);
	ds.y = r * sinf(phi);
}

/* Convert exception to float3 code. */
RT_METHOD float3 exceptionToFloat3( const unsigned int& code )
{
	return make_float3(code, 0.0f, 0.0f);
}

/* Convert exception to float4 code. */
RT_METHOD float4 exceptionToFloat4( const unsigned int& code )
{
	return make_float4(code, 0.0f, 0.0f, -1.0f);
}

#endif /* __CUDACC__ */

RT_METHOD float3 getperpendicular(const float3& v, rand_state* state)
{
	return normalize(cross(fmaxf(cross_direction(v) * 2.0f - 1.0f,
		make_float3(urandom(state), urandom(state), urandom(state)) - 0.5f), v));
}

/*
 *  optix_shader_ray.h - structures and routines for ray types on GPUs.
 */

/* Ray payloads */
struct PerRayData_radiance
{
    int nx_source;
    NxVolume medium;
    unsigned sources;
	unsigned hops;
	float3 result;
	float distance;
	float3 mirror;
	float mirror_distance;
	float tmax;			/* maximum distance (aft clipping plane) */
	float weight;
	int depth;
	int ambient_depth;
	rand_state* state;
#ifdef CONTRIB
	contrib3 rcoef;
#endif
#ifdef ANTIMATTER
	int inside;			/* counter for number of volumes traversed */
	unsigned int mask;	/* mask for materials to skip */
#endif
#ifdef DAYSIM_COMPATIBLE
	DaysimCoef dc;	/* daylight coefficients */
#endif
#ifdef RAY_COUNT
	int ray_count;
#endif
#ifdef HIT_COUNT
	int hit_count;
#endif
#ifdef HIT_TYPE
	int hit_type;
#endif
};

struct PerRayData_shadow
{
    unsigned relay;
    NxVolume medium;
    unsigned sources;
	unsigned hops;
	float3 result;
	int target;
#ifdef CONTRIB
	contrib3 rcoef;
#endif
#ifdef ANTIMATTER
	int inside;			/* counter for number of volumes traversed */
	unsigned int mask;	/* mask for materials to skip */
#endif
#ifdef DAYSIM_COMPATIBLE
	DaysimCoef dc;	/* daylight coefficients */
#endif
};

struct PerRayData_ambient
{
    float3 geometric_normal;
    unsigned hops;
	float3 result;
	int ambient_depth;
	float3 surface_point;
	float wsum;
	float3 surface_normal;
	float weight;
#ifdef DAYSIM_COMPATIBLE
	DaysimCoef dc;	/* daylight coefficients */
#endif
#ifdef HIT_COUNT
	int hit_count;
#endif
};

struct IntersectData
{
    float u,v;
    float3 pigment;
	float3 ray_direction;	/* Ray direction */
	int ray_type;		/* Ray type */
	float3 hit;			/* Ray hit point */
	float t;			/* Ray hit parameter */
	float3 world_geometric_normal;	/* World geometric normal */
	float3 world_shading_normal;	/* World shading normal */
	int surface_id;		/* Unique ID per surface (not necessarily unique per triangle) */
	MaterialData mat;	/* Material properties of intersected triangle */
};

RT_METHOD int rayorigin(PerRayData_radiance& new_prd, const PerRayData_radiance& prd, const float3& rcoef, const int& d, const int& ad);
RT_METHOD void setupPayload(PerRayData_radiance& prd);
RT_METHOD void resolvePayload(PerRayData_radiance& parent, PerRayData_radiance& prd);
RT_METHOD float rayDistance(PerRayData_radiance& prd);

/* Based on rayoringin() from raytrace.c */
RT_METHOD int rayorigin(PerRayData_radiance& new_prd, const PerRayData_radiance& prd, const float3& rcoef, const int& d, const int& ad)
{
	new_prd.weight = prd.weight * fminf(fmaxf(rcoef), 1.0f);
	if (new_prd.weight <= 0.0f)			/* check for expiration */
		return 0;

	//new_prd.seed = prd.seed;//lcg( prd.seed );
	new_prd.state = prd.state;
    new_prd.medium=prd.medium;new_prd.sources=prd.sources;
	new_prd.hops = prd.hops;
	new_prd.depth = prd.depth + d;
	new_prd.ambient_depth = prd.ambient_depth + ad;
	new_prd.tmax = d ? RAY_END : prd.tmax;
#ifdef CONTRIB
	new_prd.rcoef = prd.rcoef * rcoef;
#endif
#ifdef ANTIMATTER
	new_prd.mask = prd.mask;
	new_prd.inside = prd.inside;
#endif

	if (params.opt.maxdepth <= 0) {	/* Russian roulette */
		//if (params.opt.minweight <= 0.0f)
		//	error(USER, "zero ray weight in Russian roulette");
		if (params.opt.maxdepth < 0 && new_prd.depth > -params.opt.maxdepth)
			return 0;		/* upper reflection limit */
		if (new_prd.weight >= params.opt.minweight)
			return 1;
		if (urandom(prd.state) > new_prd.weight / params.opt.minweight)
			return 0;
#ifdef CONTRIB
		new_prd.rcoef *= params.opt.minweight / new_prd.weight;	/* promote survivor */
#endif
		new_prd.weight = params.opt.minweight;
		return 1;
	}

	return (new_prd.weight >= params.opt.minweight && new_prd.depth <= params.opt.maxdepth);
}

RT_METHOD void setupPayload(PerRayData_radiance& prd)
{
#ifdef DAYSIM_COMPATIBLE
	daysimSet(prd.dc, 0.0f);
#endif
#ifdef RAY_COUNT
	prd.ray_count = 1;
#endif
#ifdef HIT_COUNT
	prd.hit_count = 0;
#endif
}

RT_METHOD void resolvePayload(PerRayData_radiance& parent, PerRayData_radiance& prd)
{
#ifdef RAY_COUNT
	parent.ray_count += prd.ray_count;
#endif
#ifdef HIT_COUNT
	parent.hit_count += prd.hit_count;
#endif
}

RT_METHOD float rayDistance(PerRayData_radiance& prd)
{
	return bright(prd.mirror) > 0.5f * bright(prd.result) ? prd.mirror_distance : prd.distance;
}
