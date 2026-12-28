// Port of Accelerad src/rt/reinhart*.cu, tregenza.cu, klems_*.cu, disk2square.cu, uniform.cu to OptiX 9.1.
// Copyright (c) Nathaniel Jones, Massachusetts Institute of Technology.
// Distributed under the original terms in notices/Accelerad.txt.
#pragma once
RT_METHOD int nx_reinhart(const float3 direction, const NxBin& cfg)
{
	if (direction.z < 0.0f) return 0;
	float alt = (direction.z >= 1.0f) ? 90.0f : asinf(direction.z) * 180 * M_1_PIf;
	float azi = atan2f(direction.x, direction.y) * 180 * M_1_PIf;
	if (azi < 0.0f) azi += 360.0f;

	const int tnaz[] = { 30, 30, 24, 24, 18, 12, 6 };	// Number of patches per row

	float alpha = 90.0f / (cfg.dim * 7 + 0.5f);		// Separation between rows in degrees
	int r_row = (int)floor(alt / alpha);
	int rnaz = (r_row > (7 * cfg.dim - 0.5f)) ? 1 : cfg.dim * tnaz[(int)floor((r_row + 0.5f) / cfg.dim)];
	float r_inc = 360.0f / rnaz;
	int raccum = (359.9999f > 0.5f * r_inc + azi) ? (int)floor((azi + 0.5f * r_inc) / r_inc) : 0; // This is r_azn

	for (int r = 0; r < r_row; r++) {
		raccum += (r > (7 * cfg.dim - 0.5f)) ? 1 : cfg.dim * tnaz[(int)floor((r + 0.5f) / cfg.dim)];
	}

	return raccum + 1;
}
RT_METHOD int nx_reinhartb(const float3 direction, const NxBin& cfg)
{
	// Compute oriented axis angles
	const float inc_dz = -dot(direction, cfg.normal);
	const float inc_rx = -cfg.rhs * dot(direction, cross(cfg.up, cfg.normal));
	const float inc_ry = dot(direction, cfg.up) + inc_dz * dot(cfg.normal, cfg.up);

	if (inc_dz <= 0.0f) return -1;
	float alt = (inc_dz >= 1.0f) ? 90.0f : asinf(inc_dz) * 180 * M_1_PIf;
	float azi = atan2f(inc_rx, inc_ry) * 180 * M_1_PIf;
	if (azi < 0.0f) azi += 360.0f;

	const int tnaz[] = { 30, 30, 24, 24, 18, 12, 6 };	// Number of patches per row

	float alpha = 90.0f / (cfg.dim * 7 + 0.5f);		// Separation between rows in degrees
	int r_row = (int)floor(alt / alpha);
	int rnaz = (r_row > (7 * cfg.dim - 0.5f)) ? 1 : cfg.dim * tnaz[(int)floor((r_row + 0.5f) / cfg.dim)];
	float r_inc = 360.0f / rnaz;
	int raccum = (359.9999f > 0.5f * r_inc + azi) ? (int)floor((azi + 0.5f * r_inc) / r_inc) : 0; // This is r_azn

	for (int r = 0; r < r_row; r++) {
		raccum += (r > (7 * cfg.dim - 0.5f)) ? 1 : cfg.dim * tnaz[(int)floor((r + 0.5f) / cfg.dim)];
	}

	return raccum;
}
RT_METHOD int nx_tregenza(const float3 direction, const NxBin& cfg)
{
	if (direction.z >= 1.0f) return 145;
	if (direction.z < 0.0f) return 0;
	float alt = asinf(direction.z) * 180 * M_1_PIf;
	float azi = atan2f(direction.x, direction.y) * 180 * M_1_PIf;
	if (azi < 0.0f) azi += 360.0f;

	int x = 0, inc = 0;
	if (alt < 12.0f) {
		x = 1; inc = 12;
	}
	else if (alt < 24.0f) {
		x = 31; inc = 12;
	}
	else if (alt < 36.0f) {
		x = 61; inc = 15;
	}
	else if (alt < 48.0f) {
		x = 85; inc = 15;
	}
	else if (alt < 60.0f) {
		x = 109; inc = 20;
	}
	else if (alt < 72.0f) {
		x = 127; inc = 30;
	}
	else if (alt < 84.0f) {
		x = 139; inc = 60;
	}
	else
		return 145;

	int y = azi + inc / 2;
	if (y < 360)
		x += y / inc;

	return x;
}
RT_METHOD int nx_klems_full(const float3 direction, const NxBin& cfg)
{
	const float DdotN = dot(direction, cfg.normal);
	const float DdotU = dot(direction, cfg.up);
	const float NdotU = dot(cfg.normal, cfg.up);

	if (DdotN > 0) return -1; // Wrong-side ray, probably bad
	if (DdotN <= -1) return 0;
	float pol = acosf(-DdotN) * 180 * M_1_PIf;
	float azi = atan2f(-DdotU + DdotN * NdotU, -cfg.rhs * dot(direction, cross(cfg.up, cfg.normal))) * 180 * M_1_PIf;
	if (azi < 0.0f) azi += 360.0f;

	const int kpola[] = { 5, 15, 25, 35, 45, 55, 65, 75, 90 };
	const int knaz[] = { 1, 8, 16, 20, 24, 24, 24, 16, 12 };	// Number of patches per row

	int row = 0;
	while (pol > kpola[row]) // This is kfindrow
		row++;

	float inc = 360.0f / knaz[row];
	int kaccum = ((360.0f - 0.5f * inc) > azi) ? (int)floor((azi + 0.5f * inc) / inc) : 0; // This is kazn

	for (int r = 0; r < row; r++)
		kaccum += knaz[r];

	return kaccum;
}

///* Calculate the Klems bin based on klems_full.cal for north bins. */
//RT_METHOD int kbinN(const float3 direction)
//{
//	return kbin(direction, make_float3(0, -1, 0), make_float3(0, 0, 1));
//}
//
///* Calculate the Klems bin based on klems_full.cal for east bins. */
//RT_METHOD int kbinE(const float3 direction)
//{
//	return kbin(direction, make_float3(-1, 0, 0), make_float3(0, 0, 1));
//}
//
///* Calculate the Klems bin based on klems_full.cal for south bins. */
//RT_METHOD int kbinS(const float3 direction)
//{
//	return kbin(direction, make_float3(0, 1, 0), make_float3(0, 0, 1));
//}
//
///* Calculate the Klems bin based on klems_full.cal for west bins. */
//RT_METHOD int kbinW(const float3 direction)
//{
//	return kbin(direction, make_float3(1, 0, 0), make_float3(0, 0, 1));
//}
//
///* Calculate the Klems bin based on klems_full.cal for skylight bins. */
//RT_METHOD int kbinD(const float3 direction)
//{
//	return kbin(direction, make_float3(0, 0, -1), make_float3(0, 1, 0));
//}

RT_METHOD int nx_klems_half(const float3 direction, const NxBin& cfg)
{
	const float DdotN = dot(direction, cfg.normal);
	const float DdotU = dot(direction, cfg.up);
	const float NdotU = dot(cfg.normal, cfg.up);

	if (DdotN > 0) return -1; // Wrong-side ray, probably bad
	if (DdotN <= -1) return 0;
	float pol = acosf(-DdotN) * 180 * M_1_PIf;
	float azi = atan2f(-DdotU + DdotN * NdotU, -cfg.rhs * dot(direction, cross(cfg.up, cfg.normal))) * 180 * M_1_PIf;
	if (azi < 0.0f) azi += 360.0f;

	const float kpola[] = { 6.5f, 19.5f, 32.5f, 46.5f, 61.5f, 76.5f, 90.0f };
	const int knaz[] = { 1, 8, 12, 16, 20, 12, 4 };	// Number of patches per row

	int row = 0;
	while (pol > kpola[row]) // This is kfindrow
		row++;

	float inc = 360.0f / knaz[row];
	int kaccum = ((360.0f - 0.5f * inc) > azi) ? (int)floor((azi + 0.5f * inc) / inc) : 0; // This is kazn

	for (int r = 0; r < row; r++)
		kaccum += knaz[r];

	return kaccum;
}

RT_METHOD int nx_klems_quarter(const float3 direction, const NxBin& cfg)
{
	const float DdotN = dot(direction, cfg.normal);
	const float DdotU = dot(direction, cfg.up);
	const float NdotU = dot(cfg.normal, cfg.up);

	if (DdotN > 0) return -1; // Wrong-side ray, probably bad
	if (DdotN <= -1) return 0;
	float pol = acosf(-DdotN) * 180 * M_1_PIf;
	float azi = atan2f(-DdotU + DdotN * NdotU, -cfg.rhs * dot(direction, cross(cfg.up, cfg.normal))) * 180 * M_1_PIf;
	if (azi < 0.0f) azi += 360.0f;

	const int kpola[] = { 9, 27, 46, 66, 90 };
	const int knaz[] = { 1, 8, 12, 12, 8 };	// Number of patches per row

	int row = 0;
	while (pol > kpola[row]) // This is kfindrow
		row++;

	float inc = 360.0f / knaz[row];
	int kaccum = ((360.0f - 0.5f * inc) > azi) ? (int)floor((azi + 0.5f * inc) / inc) : 0; // This is kazn

	for (int r = 0; r < row; r++)
		kaccum += knaz[r];

	return kaccum;
}

RT_METHOD int nx_disk2square(const float3 direction, const NxBin& cfg)
{
	// Compute oriented axis angles
	const float inc_dz = -dot(direction, cfg.normal);
	const float inc_rx = -cfg.rhs * dot(direction, cross(cfg.up, cfg.normal));
	const float inc_ry = -dot(direction, cfg.up) - inc_dz * dot(cfg.normal, cfg.up);

	/* -1 if behind surface */
	if (inc_dz <= 0.0f) return -1;

	const float inc_den2 = inc_rx * inc_rx + inc_ry * inc_ry;
	const float inc_radf = inc_den2 > 1e-7f ? sqrtf((1 - inc_dz*inc_dz) / inc_den2) : 0.0f;

	/* Compute square position from disk coordinates */
	const float2 in_disk = make_float2(inc_rx, inc_ry) * inc_radf;
	const float in_disk_r = length(in_disk);
	float in_disk_phi = atan2f(in_disk.y, in_disk.x);
	if (in_disk_phi < -M_PI_4f)
		in_disk_phi += 2.0f * M_PIf;

	float2 out_square;
	switch ((int)floor((in_disk_phi + M_PI_4f) / M_PI_2f)) {
	case 0:
		out_square = make_float2(in_disk_r, in_disk_phi * in_disk_r / M_PI_4f);
		break;
	case 1:
		out_square = make_float2((M_PI_2f - in_disk_phi) * in_disk_r / M_PI_4f, in_disk_r);
		break;
	case 2:
		out_square = make_float2(-in_disk_r, (M_PIf - in_disk_phi) * in_disk_r / M_PI_4f);
		break;
	case 3:
		out_square = make_float2((in_disk_phi - 3 * M_PI_2f) * in_disk_r / M_PI_4f, -in_disk_r);
		break;
	case 4:
		out_square = make_float2(in_disk_r, -in_disk_r); /* Edge case */
		break;
	default:
		return -1; /* Something's wrong */
	}
	out_square = (out_square + 1.0f) / 2.0f;

	/* Compute final bin */
	return (int)floor(out_square.x * cfg.dim) * cfg.dim + (int)floor(out_square.y * cfg.dim);
}
RT_METHOD int nx_uniform(const float3 direction, const NxBin& cfg)
{
	return dot(direction, cfg.normal) < 0 ? 0 : -1;
}
