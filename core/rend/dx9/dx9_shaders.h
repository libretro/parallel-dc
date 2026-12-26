/*
	Copyright 2021 flyinghead

	This file is part of Flycast.

    Flycast is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.

    Flycast is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Flycast.  If not, see <https://www.gnu.org/licenses/>.
*/
#pragma once
/* (Direct3D's headers before the emulator's: hw/pvr/pvr_regs.h has macros
 * with the names of some of their parameters) */
#include "rend/d3d_system.h"
#include <windows.h>
#include <d3d9.h>
#include "types.h"
#include "dx9_sm2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The Direct3D 9 renderer's shaders, in shader model 3 and in shader
 * model 2: the device has one set or the other, whole, by what it says it
 * takes (dx9context_lr.c), and all of it is made when the renderer is set up.
 *
 * What a polygon's pixel shader would have been made for in the other
 * renderers (the shading instruction, the fog, the offset colour, the
 * clip...) is a flag in a constant in shader model 3, which the shader
 * branches on - every pixel of a polygon the same way, which costs the card
 * next to nothing - so that three pixel shaders cover all polygons:
 * untextured, textured, and textured through the palette. In shader model 2
 * it is dx9_sm2.h's. */
enum
{
	DX9PS_ModVol,		/* the modifier volumes, and the depth alone */
	DX9PS_Quad,			/* a picture drawn whole */
	DX9PS_Polygon,		/* the first of the polygons': */
	DX9PS_Plain = DX9PS_Polygon,	/* no texture */
	DX9PS_Texture,
	DX9PS_Palette,		/* a texture of palette indexes */
	DX9PS_Count,
	DX9PS_Sm2Count = DX9PS_Polygon + DX9SM2_Polygons	/* (in shader model 2: DX9SM2_*) */
};

enum
{
	DX9VS_Main,
	DX9VS_ModVol,		/* positions alone */
	DX9VS_Quad,
	DX9VS_Count
};

/* The constant registers */
enum
{
	/* vertex shaders */
	DX9VC_NormalScale = 0,
	DX9VC_NormalOffset = 1,
	DX9VC_HalfPixel = 2,		/* half a pixel of the viewport, in clip space */
	DX9VC_DepthScale = 3,		/* 1/fZ_max, 1 / the normal matrix's z scale (rend/depth_scale.h) */
	/* pixel shaders: the frame's, c0 to c4, and the polygon's, c5 and c6
	 * (shader model 2's polygons: dx9_sm2.h) */
	DX9PC_ColorClampMin = 0,
	DX9PC_ColorClampMax = 1,
	DX9PC_FogColRam = 2,
	DX9PC_FogColVert = 3,
	DX9PC_FrameParams = 4,		/* alpha test value, fog density, shadow scale */
	DX9PC_ClipTest = 5,
	DX9PC_PolyParams = 6,		/* trilinear alpha, palette index */
	DX9PC_Flags = 8,			/* c8 to c11: DX9B_*, bit i component i % 4 of register i / 4 */
	DX9PC_Quad = 7				/* the quad's colour multiplier */
};

/* Samplers: the polygon's texture, the palette, the fog table */
enum { DX9S_Texture = 0, DX9S_Palette = 1, DX9S_Fog = 2 };

/* Made for @device, of shader model @model (3 or 2) */
bool dx9_shaders_init(IDirect3DDevice9 *device, int model);
void dx9_shaders_term(void);
/* (DX9PS_*, DX9VS_*) */
IDirect3DPixelShader9 *dx9_shaders_ps(int which);
IDirect3DVertexShader9 *dx9_shaders_vs(int which);

#ifdef __cplusplus
}
#endif
