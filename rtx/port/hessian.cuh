// Adapted from Accelerad ambient_normal.cu. See notices/Accelerad.txt.
// Per-thread row scratch is partitioned by record before calling ambHessian.
#pragma once
#include "matrix.cuh"
typedef NxSample AmbientSample;
typedef struct {
    unsigned ns;
    float3 ux,uy;
    NxSample *samples;
    Matrix<3,3> *row;
    float3 *grad;
} AMBHEMI;
#define ambsam(i,j) hp->samples[(i)*hp->ns+(j)]
#define hessrow(j) hp->row[j]
#define gradrow(j) hp->grad[j]
#ifndef NULL
#define NULL nullptr
#endif
#define maxarad params.opt.maxarad
#define minarad params.opt.minarad
#define ambacc params.opt.ambacc
#define CORRAL
typedef struct {
	float3 r_i, r_i1, e_i, rcp, rI2_eJ2;
	float I1, I2;
} FFTRI;		/* vectors and coefficients for Hessian calculation */

/* Return brightness of farthest ambient sample */
RT_METHOD float back_ambval( const AmbientSample *n1, const AmbientSample *n2, const AmbientSample *n3 )
{
	if (n1->d <= n2->d) {
		if (n1->d <= n3->d)
			return(n1->v.y);
		return(n3->v.y);
	}
	if (n2->d <= n3->d)
		return(n2->v.y);
	return(n3->v.y);
}

/* Compute vectors and coefficients for Hessian/gradient calcs */
RT_METHOD void comp_fftri( FFTRI *ftp, const AmbientSample *n0, const AmbientSample *n1, const float3& hit )
{
	ftp->r_i = n0->p - hit;
	ftp->r_i1 = n1->p - hit;
	ftp->e_i = n1->p - n0->p;
	ftp->rcp = cross( ftp->r_i, ftp->r_i1 );
	const float rdot_cp = 1.0f / dot( ftp->rcp, ftp->rcp );
	const float dot_e = dot( ftp->e_i, ftp->e_i );
	const float dot_er = dot( ftp->e_i, ftp->r_i );
	const float rdot_r = 1.0f / dot( ftp->r_i, ftp->r_i );
	const float rdot_r1 = 1.0f / dot( ftp->r_i1, ftp->r_i1 );
	ftp->I1 = acosf(clamp(dot(ftp->r_i, ftp->r_i1) * sqrtf(rdot_r * rdot_r1), -1.0f, 1.0f)) * sqrtf(rdot_cp);
	ftp->I2 = ( dot( ftp->e_i, ftp->r_i1 ) * rdot_r1 - dot_er * rdot_r + dot_e * ftp->I1 ) * 0.5f * rdot_cp;
	const float J2 =  ( 0.5f * ( rdot_r - rdot_r1 ) - dot_er * ftp->I2 ) / dot_e;
	ftp->rI2_eJ2 = ftp->I2 * ftp->r_i + J2 * ftp->e_i;
}

/* Compose 3x3 matrix from two vectors */
RT_METHOD Matrix<3,3> compose_matrix( const float3& va, const float3& vb )
{
	Matrix<3,3> mat;
	mat.setRow( 0, va * vb.x + vb * va.x );
	mat.setRow( 1, va * vb.y + vb * va.y );
	mat.setRow( 2, va * vb.z + vb * va.z );
	return mat;
}

/* Compute partial 3x3 Hessian matrix for edge */
RT_METHOD Matrix<3,3> comp_hessian( FFTRI *ftp, const float3& normal )
{
					/* compute intermediate coefficients */
	float d1 = 1.0f / dot( ftp->r_i, ftp->r_i );
	float d2 = 1.0f / dot( ftp->r_i1, ftp->r_i1 );
	float d3 = 1.0f / dot( ftp->e_i, ftp->e_i );
	float d4 = dot( ftp->e_i, ftp->r_i );
	const float I3 = ( dot( ftp->e_i, ftp->r_i1 ) * d2 * d2 - d4 * d1 * d1 + 3.0f / d3 * ftp->I2 ) / ( 4.0f * dot( ftp->rcp, ftp->rcp ) );
	const float J3 = 0.25f * d3 * ( d1 * d1 - d2 * d2 ) - d4 * d3 * I3;
	const float K3 = d3 * ( ftp->I2 - I3 / d1 - 2.0f * d4 * J3);
					/* intermediate matrices */
	const float3 ncp = cross( normal, ftp->e_i );
	const Matrix<3,3> m1 = compose_matrix( ncp, ftp->rI2_eJ2 );
	const Matrix<3,3> m2 = compose_matrix( ftp->r_i, ftp->r_i );
	const Matrix<3,3> m3 = compose_matrix( ftp->e_i, ftp->e_i );
	const Matrix<3,3> m4 = compose_matrix( ftp->r_i, ftp->e_i );
	d1 = dot( normal, ftp->rcp );
	d2 = -d1 * ftp->I2;
	d1 *= 2.0f;
					/* final matrix sum */
	Matrix<3,3> hess = m1 + d1 * ( I3 * m2 + K3 * m3 + 2.0f * J3 * m4 );
	hess += d2 * Matrix<3,3>::identity();
	hess *= -M_1_PIf;
	return hess;
}

/* Compute partial displacement form factor gradient for edge */
RT_METHOD float3 comp_gradient( FFTRI *ftp, const float3& normal )
{
	const float f1 = 2.0f * dot( normal, ftp->rcp );
	const float3 ncp = cross( normal, ftp->e_i );
	return ( 0.5f * M_1_PIf ) * ( ftp->I1 * ncp + f1 * ftp->rI2_eJ2 );
}

/* Compute anisotropic radii and eigenvector directions */
RT_METHOD Matrix<2,2> eigenvectors( Matrix<2,3> *uv, float2 *ra, Matrix<3,3> *hessian )
{
					/* project Hessian to sample plane */
	const Matrix<2,2> hess2 = *uv * *hessian * uv->transpose();
					/* compute eigenvalue(s) */
	float2 evalue;
	const unsigned int i = quadratic( &evalue, 1.0f, -hess2[0] - hess2[3], hess2[0] * hess2[3] - hess2[1] * hess2[2] );
	if (!i || ((evalue.x = fabsf(evalue.x)) <= FTINY*FTINY) | ((evalue.y = fabsf(evalue.y)) <= FTINY*FTINY) ) {
		*ra = make_float2( maxarad );
		return Matrix<2,2>::identity();
	}
	float slope1;
	if ( evalue.x > evalue.y ) {
		*ra = sqrtf( sqrtf ( 4.0f / evalue ) );
		slope1 = evalue.y;
	} else {
		*ra = make_float2( sqrtf( sqrtf ( 4.0f / evalue.y ) ), sqrtf( sqrtf ( 4.0f / evalue.x ) ) );
		slope1 = evalue.x;
	}
					/* compute unit eigenvectors */
	if ( fabsf( hess2[1] ) <= FTINY )
		return Matrix<2,2>::identity();			/* uv OK as is */
	slope1 = ( slope1 - hess2[0] ) / hess2[1];
	const float xmag1 = sqrtf( 1.0f / ( 1.0f + slope1 * slope1 ) );
	Matrix<2,2> ab;
	ab[0] = ab[3] = slope1 * xmag1;
	ab[1] = -xmag1;
	ab[2] = xmag1;
	*uv = ab * *uv;

	/* needed for ambcorral */
	return ab;
}


RT_METHOD void ambHessian( AMBHEMI *hp, Matrix<2,3> *uv, float2 *ra, float2 *pg, const float3& normal, const float3& hit )
{
	Matrix<3,3> hessian;
	float3 gradient = make_float3( 0.0f );
	hessian.setRow( 0, gradient ); // Set zero matrix
	hessian.setRow( 1, gradient );
	hessian.setRow( 2, gradient );
	FFTRI fftr;
					/* be sure to assign unit vectors */
	uv->setRow( 0, hp->ux );
	uv->setRow( 1, hp->uy );
			/* clock-wise vertex traversal from sample POV */
					/* compute first row of edges */
	for (unsigned int j = 0; j < hp->ns-1; j++) {
		comp_fftri(&fftr, &ambsam(0, j), &ambsam(0, j + 1), hit);
		if (ra != NULL)
			hessrow(j) = comp_hessian( &fftr, normal );
		if (pg != NULL)
			gradrow(j) = comp_gradient( &fftr, normal );
	}
					/* sum each row of triangles */
	for (unsigned int i = 0; i < hp->ns - 1; i++) {
	    Matrix<3,3> hesscol;	/* compute first vertical edge */
	    float3 gradcol;
		comp_fftri(&fftr, &ambsam(i, 0), &ambsam(i + 1, 0), hit);
		if (ra != NULL)
			hesscol = comp_hessian( &fftr, normal );
		if (pg != NULL)
			gradcol = comp_gradient( &fftr, normal );
		for (unsigned int j = 0; j < hp->ns - 1; j++) {
			Matrix<3,3> hessdia;	/* compute triangle contributions */
			float3 graddia;
			float backg = back_ambval(&ambsam(i, j), &ambsam(i, j + 1), &ambsam(i + 1, j));
						/* diagonal (inner) edge */
			comp_fftri(&fftr, &ambsam(i, j + 1), &ambsam(i + 1, j), hit);
			if (ra != NULL) {
				hessdia = comp_hessian( &fftr, normal );
				hessian += backg * ( hessrow(j) + hessdia - hesscol );
			}
			if (pg != NULL) {
				graddia = comp_gradient( &fftr, normal );
				gradient += backg * ( gradrow(j) + graddia - gradcol );
			}
						/* initialize edge in next row */
			comp_fftri(&fftr, &ambsam(i + 1, j + 1), &ambsam(i + 1, j), hit);
			if (ra != NULL)
				hessrow(j) = comp_hessian( &fftr, normal );
			if (pg != NULL)
				gradrow(j) = comp_gradient( &fftr, normal );
						/* new column edge & paired triangle */
			backg = back_ambval(&ambsam(i + 1, j + 1), &ambsam(i + 1, j), &ambsam(i, j + 1));
			comp_fftri(&fftr, &ambsam(i, j + 1), &ambsam(i + 1, j + 1), hit);
			if (ra != NULL) {
				hesscol = comp_hessian( &fftr, normal );
				hessian += backg * ( hessrow(j) - hessdia + hesscol );
				if ( i < hp->ns-2 )
					hessrow(j) *= -1.0f;
			}
			if (pg != NULL) {
				gradcol = comp_gradient( &fftr, normal );
				gradient += backg * ( gradrow(j) - graddia + gradcol );
				if ( i < hp->ns-2 )
					gradrow(j) = -gradrow(j);
			}
	    }
	}
					/* release row buffers */
	
	if (ra != NULL)			/* extract eigenvectors & radii */
		eigenvectors( uv, ra, &hessian );
	if (pg != NULL) {		/* tangential position gradient */
		*pg = *uv * gradient;
	}
}

/* Compute direction gradient from a hemispherical sampling */
RT_METHOD void ambdirgrad( AMBHEMI *hp, const float3& u, const float3& v, float2 *dg, const float3& normal, const float3& hit )
{
	float2 dgsum = make_float2( 0.0f );	/* sum values times -tan(theta) */
	for (unsigned int i = 0; i < hp->ns; i++)
		for (unsigned int j = 0; j < hp->ns; j++) {
			const AmbientSample ap = ambsam(i, j);
					/* use vector for azimuth + 90deg */
			float3 vd = ap.p - hit;
					/* brightness over cosine factor */
			float gfact = dot(normal, vd);
			if (gfact < FTINY)
				gfact = FTINY;
			gfact = ap.v.y / gfact;
					/* sine = proj_radius/vd_length */
			dgsum.x -= dot( v, vd ) * gfact;
			dgsum.y += dot( u, vd ) * gfact;
		}
	*dg = dgsum / (hp->ns*hp->ns);
}

/* Compute potential light leak direction flags for cache value */
RT_METHOD unsigned int ambcorral( AMBHEMI *hp, Matrix<2,3> *uv, const float2& r, const float3& hit )
{
	const float max_d = 1.0f / ( minarad * ambacc + 0.001f );
	const float ang_res = M_PI_2f / hp->ns;
	const float ang_step = ang_res / ( (int)( 16.0f * M_1_PIf * ang_res ) + ( 1.01f ) );
	float avg_d = 0.0f;
	unsigned int flgs = 0u;
					/* don't bother for a few samples */
	if (hp->ns < 8)
		return(0u);
					/* check distances overhead */
	for (unsigned int i = hp->ns * 3 / 4; i-- > hp->ns >> 2;)
		for (unsigned int j = hp->ns * 3 / 4; j-- > hp->ns >> 2;)
			avg_d += ambsam(i, j).d;
	avg_d *= 4.0f / ( hp->ns * hp->ns );
	if ( avg_d * r.x >= 1.0f )		/* ceiling too low for corral? */
		return(0u);
	if ( avg_d >= max_d )		/* insurance */
		return(0u);
					/* else circle around perimeter */
	for (unsigned int i = 0; i < hp->ns; i++)
		for (unsigned int j = 0; j < hp->ns; j += !i | (i == hp->ns - 1) ? 1 : hp->ns - 1) {
			const AmbientSample ap = ambsam(i, j);
			if ( ( ap.d <= FTINY ) | ( ap.d >= max_d ) )
				continue;	/* too far or too near */
			const float2 u = *uv * ( ap.p - hit );
			if ( ( r.x*r.x * u.x*u.x + r.y*r.y * u.y*u.y ) * ap.d*ap.d <= u.x*u.x + u.y*u.y )
				continue;	/* occluder outside ellipse */
			const float ang = atan2f( u.y, u.x );	/* else set direction flags */
			for ( float a1 = ang - ang_res; a1 <= ang + ang_res; a1 += ang_step )
				flgs |= 1u<<(int)( 16.0f * M_1_PIf * ( a1 + 2.0f * M_PIf * ( a1 < 0.0f ) ) );
	    }
	return(flgs);
}

#undef ambsam
#undef gradrow
#undef hessrow
RT_METHOD void nx_finish(AMBHEMI& hp, NxRecord& rec,const float3& normal) {
    Matrix<2,3> matrix;
    Matrix<2,3>* uv=&matrix;
    float2 *ra=&rec.rad,*pg=&rec.gpos,*dg=&rec.gdir;
    unsigned* crlp=&rec.corral;
    float wt=rec.weight;
    float3 hit=rec.pos;
    float d=bright(rec.val),K=0.01f;
    if(d>FTINY)d=0.99f/d;
    else{K=1.f;d=0.f;pg=nullptr;dg=nullptr;crlp=nullptr;}
    for(unsigned i=0;i<hp.ns*hp.ns;++i)
        hp.samples[i].v.y=bright(hp.samples[i].v)*d+K;
	ambHessian( &hp, uv, ra, pg, normal, hit );

	if (dg != NULL)			/* compute direction gradient */
		ambdirgrad( &hp, uv->getRow(0), uv->getRow(1), dg, normal, hit );

	if (ra != NULL) {		/* scale/clamp radii */
		if (pg != NULL) {
			if ( ra->x * (d = fabsf( pg->x ) ) > 1.0f )
				ra->x = 1.0f / d;
			if ( ra->y * (d = fabsf( pg->y ) ) > 1.0f )
				ra->y = 1.0f / d;
			if ( ra->x > ra->y )
				ra->x = ra->y;
		}
		if ( ra->x < minarad ) {
			ra->x = minarad;
			if ( ra->y < minarad )
				ra->y = minarad;
		}
		*ra *= 1.0f / sqrtf( wt );
		if ( ra->y > 2.0f * ra->x )
			ra->y = 2.0f * ra->x;
		if ( ra->y > maxarad ) {
			ra->y = maxarad;
			if ( ra->x > maxarad )
				ra->x = maxarad;
		}
#ifdef CORRAL
					/* flag encroached directions */
		if (crlp != NULL)
			*crlp = ambcorral( &hp, uv, *ra * ambacc, hit );
#endif /* CORRAL */
		if (pg != NULL) {	/* cap gradient if necessary */
			d = pg->x*pg->x * ra->x*ra->x + pg->y*pg->y * ra->y*ra->y;
			if ( d > 1.0f ) {
				*pg *= 1.0f / sqrtf(d);
			}
		}
	}

    rec.ndir=encodedir(normal);
    rec.udir=encodedir(matrix.getRow(0));
}
#undef ambacc
#undef maxarad
#undef minarad
#undef CORRAL
