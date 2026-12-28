// Port of Accelerad src/rt/skybright.cu, perezlum.cu, utah.cu to OptiX 9.1.
// Copyright (c) Nathaniel Jones, Massachusetts Institute of Technology.
// Distributed under the original terms in notices/Accelerad.txt.
#pragma once
RT_METHOD float3 nx_skybright(float3 direction,const NxPattern& p)
{
	const float* x=p.a; unsigned type=x[0]; float zenith=x[1],ground=x[2],factor=x[3]; float3 sun={x[4],x[5],x[6]};
	//rtPrintf("SkyBright Recieved (%f, %f, %f)\n", direction.x, direction.y, direction.z);

	const float3 dir = mul33(p.m,direction);

	const float cosgamma = 0.999999f * dot(dir, sun); // cosgamma = Dx*A8 + Dy*A9 + Dz*A10; // Adjusted to keep in range [-1,1]
	const float gamma = acosf(cosgamma); // gamma = Acos(cosgamma);		{ angle from sun to this point in sky }
	//float dz = dir.z;
	float sky = zenith; // unifsky = A2; select(A1, sunnysky, cloudysky, unifsky, intersky)

	if (type == 1u) { // CIE clear
		sky *= ( 0.91f + 10.0f * expf( -3.0f * gamma ) + 0.45f * cosgamma * cosgamma ) / factor;
		if ( dir.z > 0.01f ) {
			sky *= 1.0f - expf(-0.32f / dir.z );
		}
		//sunnysky = A2 * (.91 + 10*exp(-3*gamma) + .45*cosgamma*cosgamma)
	    //  *  if( Dz - .01, 1.0 - exp(-.32/Dz), 1.0) / A4;
	} else if (type == 2u) { // CIE overcast
		sky *= ( 1.0f + 2.0f * dir.z ) / 3.0f; // cloudysky = A2 * (1 + 2*Dz)/3;
	} else if (type == 4u) { // CIE intermediate
		float zt = acosf(sun.z); // zt = Acos(A10);			{ angle from zenith to sun }
		float eta = acosf(dir.z); // eta = Acos(Dz);			{ angle from zenith to this point in sky }
		sky *= ( ( 1.35f * sinf( 5.631f - 3.59f * eta ) + 3.12f ) * sinf( 4.396f - 2.6f * zt) + 6.37f - eta ) / 2.326f *
			expf( gamma * -0.563f * ( ( 2.629f - eta ) * ( 1.562f - zt ) + 0.812f ) ) / factor;
		//intersky = A2 * ( (1.35*sin(5.631-3.59*eta)+3.12)*sin(4.396-2.6*zt)
		//	+ 6.37 - eta ) / 2.326 *
		// exp(gamma*-.563*((2.629-eta)*(1.562-zt)+.812)) / A4;
	}

	const float a = powf(dir.z + 1.01f, 10.0f);
	const float b = powf(dir.z + 1.01f, -10.0f);

	const float skybr = (a * sky + b * ground) / (a + b); // wmean(a, x, b, y) = (a*x+b*y)/(a+b);
	return make_float3(skybr);
}
RT_METHOD float3 nx_perezlum(float3 direction,const NxPattern& p)
{
	const float* x=p.a; float diffuse=x[0],ground=x[1]; struct {float a,b,c,d,e;} coef={x[2],x[3],x[4],x[5],x[6]}; float3 sun={x[7],x[8],x[9]};
	//rtPrintf("PerezLum Recieved (%f, %f, %f)\n", direction.x, direction.y, direction.z);

	const float3 dir = mul33(p.m,direction);

	const float cosgamma = 0.999999f * dot(dir, sun); // cosgamma = Dx*A8 + Dy*A9 + Dz*A10; // Adjusted to keep in range [-1,1]
	const float gamma = acosf(cosgamma); // gamma = Acos(cosgamma);		{ angle from sun to this point in sky }
	//float zt = acos(sun.z); // zt = Acos(A10);			{ angle from zenith to sun }
	//float eta = acos(dir.z); // eta = Acos(Dz);			{ angle from zenith to this point in sky }

	float dz = dir.z;
	if (dz < 0.01f) {
		dz = 0.01f;
	}

	const float intersky = diffuse * (1.0f + coef.a * expf( coef.b / dz ) ) * ( 1.0f + coef.c * expf(coef.d * gamma) + coef.e * cosgamma * cosgamma );
	//intersky = if( (Dz-0.01),  
	//		A1 * (1 + A3*Exp(A4/Dz) ) * ( 1 + A5*Exp(A6*gamma) + A7*cos(gamma)*cos(gamma) ),
	//		A1 * (1 + A3*Exp(A4/0.01) ) * ( 1 + A5*Exp(A6*gamma) + A7*cos(gamma)*cos(gamma) ) );

	const float a = powf(dir.z + 1.01f, 10.0f);
	const float b = powf(dir.z + 1.01f, -10.0f);

	const float skybright = (a * intersky + b * ground) / (a + b); // wmean(a, x, b, y) = (a*x+b*y)/(a+b);
	return make_float3(skybright);
}
RT_METHOD float perez(const float& theta, const float& gamma, const float& a, const float& b, const float& c, const float& d, const float& e)
{
	const float cosGamma = cosf(gamma);
	//return (1.0f + a * expf(b / cosf(theta))) * (1.0f + c * expf(d * gamma) + e * cosGamma * cosGamma);
	return (1.0f + a * expf(b / (0.004f + abs(cosf(theta))))) * (1.0f + c * expf(d * gamma) + e * cosGamma * cosGamma);
}

// From Preetham, Shirley, Smits, "A Practical, Analytical Model for Daylight"
// Converted to Radiance by Mark J.Stock, mstock@umich.edu
// This function replicates the algorithm in utah.cal.
RT_METHOD float3 nx_utah(float3 direction,const NxPattern& p)
{
	const float* x=p.a; float turbidity=x[0]; float3 sun={x[1],x[2],x[3]}; bool monochrome=p.kind==NX_UTAH;
	const float3 dir = mul33(p.m,direction);

	const float cosgamma = 0.999999f * dot(dir, sun); // cosgamma = Dx*A8 + Dy*A9 + Dz*A10; // Adjusted to keep in range [-1,1]
	const float gamma = acosf(cosgamma); // gamma = Acos(cosgamma);		{ angle from sun to this point in sky }
	const float theta = acosf(dir.z); // theta = Acos(Dz);		{ angle from zenith to this point in sky }
	const float thetas = acosf(sun.z); // thetas = Acos(A4);		{ angle from zenith to sun }
	const float turb = clamp(turbidity, 1.2f, 6.0f); // turb = bound(1.2, A1, 6.);	{ clamp the bounds of turbidity }

	/* zenith brightness, chromaticity */
	float yyz = (4.0453f * turb - 4.971f) * tanf((0.4444f - turb / 120.0f) * (3.1415927f - 2.0f * thetas)) - 0.2155f * turb + 2.4192f;
	if (yyz <= 0.0f)
		yyz = 0.0f;
	const float xz = 0.25886f + 0.00394f * turb + thetas * (0.06052f - 0.03202f * turb * (1.0f - 0.065272f * turb) + thetas * (-0.21196f + 0.06377f * turb * (1.0f - 0.058805f * turb) + thetas * (0.11693f - 0.02903f * turb * (1.0f - 0.057182f * turb))));
	const float yz = 0.26688f + 0.00516f * turb + thetas * (0.0667f - 0.04153f * turb * (1.0f - 0.07633f * turb) + thetas * (-0.26756f + 0.0897f * turb * (1.0f - 0.068004f * turb) + thetas * (0.15346f - 0.04214f * turb * (1.0f - 0.065259f * turb))));

	/* distribution coefficients for luminance, chromaticity; functions of turbidity */
	const float ayy = 0.1787f * turb - 1.463f;
	const float byy = -0.3554f * turb + 0.4275f;
	const float cyy = -0.0227f * turb + 5.3251f;
	const float dyy = 0.1206f * turb - 2.5771f;
	const float eyy = -0.067f * turb + 0.3703f;

	const float ax = -0.0193f * turb - 0.2593f;
	const float bx = -0.0665f * turb + 0.0008f;
	const float cx = -0.0004f * turb + 0.2125f;
	const float dx = -0.0641f * turb - 0.8989f;
	const float ex = -0.0033f * turb + 0.0452f;

	const float ay = -0.0167f * turb - 0.2608f;
	const float by = -0.095f * turb + 0.0092f;
	const float cy = -0.0079f * turb + 0.2102f;
	const float dy = -0.0441f * turb - 1.6537f;
	const float ey = -0.0109f * turb + 0.0529f;

	/* point values for luminance, chromaticity */
	float yyp = yyz * perez(theta, gamma, ayy, byy, cyy, dyy, eyy) / perez(0.0f, thetas, ayy, byy, cyy, dyy, eyy);
	const float xp = xz * perez(theta, gamma, ax, bx, cx, dx, ex) / perez(0.0f, thetas, ax, bx, cx, dx, ex);
	const float yp = yz * perez(theta, gamma, ay, by, cy, dy, ey) / perez(0.0f, thetas, ay, by, cy, dy, ey);

	/* hack to allow stars to shine through haze at dusk and dawn */
	if (sun.z <= 0.05f)
		yyp *= expf(20.0f * (sun.z - 0.05f));

	/* output brightness */
	float3 skybr = make_float3(yyp);
	if (monochrome)
		return skybr;

	/* output radiance */

	/* first, tristimulus values(are these CIE XYZ ? ) */
	skybr.x *= xp / yp;
	if (xp + yp < 1.0f)
		skybr.z *= (1.0f - xp - yp) / yp;
	else
		skybr.z = 0.0f;

	/* convert using CIE M^-1 matrix from http://www.brucelindbloom.com/Eqn_RGB_XYZ_Matrix.html */
	const float xyz2rgb[9] = {
		2.3706743f, -0.9000405f, -0.4706338f,
		-0.513885f, 1.4253036f, 0.0885814f,
		0.0052982f, -0.0146949f, 1.0093968f };
	return mul33(xyz2rgb,skybr);
}
