// Radiance object codes from src/common/otypes.h. See License.txt.
#pragma once
#define  OBJ_FACE	0		/* polygon */
#define  OBJ_CONE	1		/* cone */
#define  OBJ_SPHERE	2		/* sphere */
#define  TEX_FUNC	3		/* surface texture function */
#define  OBJ_RING	4		/* disk */
#define  OBJ_CYLINDER	5		/* cylinder */
#define  OBJ_INSTANCE	6		/* octree instance */
#define  OBJ_CUP	7		/* inverted cone */
#define  OBJ_BUBBLE	8		/* inverted sphere */
#define  OBJ_TUBE	9		/* inverted cylinder */
#define  OBJ_MESH	10		/* mesh instance */
#define  MOD_ALIAS	11		/* modifier alias */
#define  MAT_PLASTIC	12		/* plastic surface */
#define  MAT_METAL	13		/* metal surface */
#define  MAT_GLASS	14		/* thin glass surface */
#define  MAT_TRANS	15		/* translucent material */
#define  MAT_DIELECTRIC	16		/* dielectric material */
#define  MAT_PLASTIC2	17		/* anisotropic plastic */
#define  MAT_METAL2	18		/* anisotropic metal */
#define  MAT_TRANS2	19		/* anisotropic translucent material */
#define  MAT_INTERFACE	20		/* dielectric interface */
#define  MAT_PFUNC	21		/* plastic brdf function */
#define  MAT_MFUNC	22		/* metal brdf function */
#define  PAT_BFUNC	23		/* brightness function */
#define  PAT_BDATA	24		/* brightness data */
#define  PAT_BTEXT	25		/* monochromatic text */
#define  PAT_CPICT	26		/* color picture */
#define  MAT_GLOW	27		/* proximity light source */
#define  OBJ_SOURCE	28		/* distant source */
#define  MAT_LIGHT	29		/* primary light source */
#define  MAT_ILLUM	30		/* secondary light source */
#define  MAT_SPOT	31		/* spot light source */
#define  MAT_MIST	32		/* mist medium */
#define  MAT_MIRROR	33		/* mirror (secondary source) */
#define  MAT_TFUNC	34		/* trans brdf function */
#define  MAT_BRTDF	35		/* BRTD function */
#define  MAT_BSDF	36		/* BSDF data file */
#define  MAT_ABSDF	37		/* aperture BSDF data file */
#define  MAT_PDATA	38		/* plastic brdf data */
#define  MAT_MDATA	39		/* metal brdf data */
#define  MAT_TDATA	40		/* trans brdf data */
#define  PAT_CFUNC	41		/* color function */
#define  MAT_CLIP	42		/* clipping surface */
#define  PAT_CDATA	43		/* color data */
#define  PAT_CTEXT	44		/* colored text */
#define  TEX_DATA	45		/* surface texture data */
#define  MIX_FUNC	46		/* mixing function */
#define  MIX_DATA	47		/* mixing data */
#define  MIX_TEXT	48		/* mixing text */
#define  MIX_PICT	49		/* mixing picture */
#define  MAT_DIRECT1	50		/* unidirecting material */
#define  MAT_DIRECT2	51		/* bidirecting material */
#define  MAT_ASHIKHMIN	52		/* Ashikhmin-Shirley BRDF material */
