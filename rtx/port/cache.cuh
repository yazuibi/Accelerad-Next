// Port of Accelerad ambient_records.cu to a compact point-query tree.
// Retains the direction, radius, level, translation and rotation tests.
// See notices/Accelerad.txt.
#pragma once
/* Plug a potential leak where ambient cache value is occluded */
RT_METHOD int plugaleak(const PerRayData_ambient& prd,const NxRecord* record, const float3& anorm, const float3& normal, float ang)
{
	const float cost70sq = 0.1169778f;	/* cos(70deg)^2 */
	float2 t;

	ang += 2.0f * M_PIf * (ang < 0);			/* check direction flags */
	if ( !(record->corral>>((int)(ang * 16.0f * M_1_PIf)&31) & 1) )
		return(0);
	/*
	 * Generate test ray, targeting 20 degrees above sample point plane
	 * along surface normal from cache position.  This should be high
	 * enough to miss local geometry we don't really care about.
	 */
	float3 vdif = record->pos - prd.surface_point;
	float normdot = dot(anorm, normal);
	float ndotd = dot(vdif, normal);
	float nadotd = dot( vdif, anorm );
	float a = normdot * normdot - cost70sq;
	float b = 2.0f * ( normdot * ndotd - nadotd * cost70sq );
	float c = ndotd * ndotd - dot( vdif, vdif ) * cost70sq;
	if ( quadratic( &t, a, b, c ) != 2 )
		return(1);			/* should rarely happen */
    if(t.y<=FTINY||prd.hops>=params.opt.hops)return 1;
    float3 v=vdif+anorm*t.y;
    float len=length(v);
    float eps=ray_start(prd.surface_point,RAY_START);
    if(len<=eps*2.f)return 0;
    unsigned hit=1,pad=0,kind=NX_PROBE;
    optixTrace(params.gas,prd.surface_point,v/len,eps,len-eps,0.f,255,
        OPTIX_RAY_FLAG_TERMINATE_ON_FIRST_HIT | OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT,0,1,0,hit,pad,kind);
    return int(hit);
}
RT_METHOD void sumambient(PerRayData_ambient& prd,const NxRecord& record) {
    float3 w=decodedir(record.ndir);
	/* Ambient level test. */
	if ( int(record.lvl) > prd.ambient_depth )
		return;
	if (int(record.lvl) == prd.ambient_depth && record.weight < 0.9f * prd.weight)
		return;

	const float3 normal = prd.geometric_normal;

	/* Direction test using unperturbed normal */
	float d = dot(w, normal); // Ray direction is unperturbed surface normal
	if ( d <= 0.0f )		/* >= 90 degrees */
		return;
	if (d > 1.0f)
		d = 1.0f;

	float delta_r2 = 2.0f - 2.0f * d;	/* approx. radians^2 */
	const float minangle = 10.0f * M_PIf / 180.0f;
	float maxangle = minangle + params.opt.ambacc;
	/* adjust maximum angle */
	if (prd.weight < 0.6f)
		maxangle = (maxangle - M_PI_2f) * powf(prd.weight, 0.13f) + M_PI_2f;
	if ( delta_r2 >= maxangle * maxangle )
		return;

	/* Modified ray behind test */
	float3 ck0 = prd.surface_point - record.pos;
	d = dot( ck0, w );
	if ( d < -params.opt.minarad * params.opt.ambacc - 0.001f )
		return;
	d /= record.rad.x;
	float delta_t2 = d * d;
	if ( delta_t2 >= params.opt.ambacc * params.opt.ambacc )
		return;

	/* Elliptical radii test based on Hessian */
	float3 u = decodedir( record.udir );
	float3 v = cross( w, u );
	float uu, vv;
	d = (uu = dot( ck0, u )) / record.rad.x;
	delta_t2 += d * d;
	d = (vv = dot( ck0, v )) / record.rad.y;
	delta_t2 += d * d;
	if ( delta_t2 >= params.opt.ambacc * params.opt.ambacc )
		return;

	/* Test for potential light leak */
	if (record.corral && plugaleak(prd,&record, w, normal, atan2f(vv, uu)))
		return;

	/* Extrapolate value and compute final weight (hat function) */
	/* This is extambient from ambient.c */
	/* gradient due to translation */
	d = 1.0f + dot( ck0, record.gpos.x * u + record.gpos.y * v );

	/* gradient due to rotation */
	ck0 = cross( w, prd.surface_normal );
	d += dot( ck0, record.gdir.x * u + record.gdir.y * v );

	if ( d <= 0.05f )
		return;

	float wt = (1.0f - sqrtf(delta_r2) / maxangle) * (1.0f - sqrtf(delta_t2) / params.opt.ambacc);
	prd.wsum += wt;

	prd.result += record.val * (d * wt);
}
NX_CALL void nx_cache(PerRayData_ambient& prd) {
    for(unsigned i=0;i<params.amb.nodes;){
        const NxNode& n=params.amb.tree[i];
        float3 pt=prd.surface_point;
        if(pt.x<n.lo.x||pt.y<n.lo.y||pt.z<n.lo.z||
           pt.x>n.hi.x||pt.y>n.hi.y||pt.z>n.hi.z){i=n.skip;continue;}
        for(unsigned j=n.first;j<n.end;++j)sumambient(prd,params.amb.records[j]);
        ++i;
    }
}
