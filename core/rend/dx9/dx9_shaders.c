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
/* The shaders themselves are dx9_shaders.hlsl; what is in the core is their
 * bytecode, in shader model 3 and in shader model 2 (dx9_dxbc.inc,
 * tools/rend/kernels_dx9.sh), and it goes to the device from where it is. */
#include <string.h>
#include "dx9_shaders.h"

/* (as dx9context_lr.h's DX9_RELEASE, which this does not include) */
#define DX9_SHADER_RELEASE(p) do { if ((p) != NULL) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)

typedef DWORD dx9_dxbc_word;
#include "dx9_dxbc.inc"

/* (what is made of them is what is there) */
typedef char dx9_shaders_check[(sizeof(dx9_sm3_at) / sizeof(dx9_sm3_at[0]) == DX9VS_Count + DX9PS_Count
		&& sizeof(dx9_sm2_at) / sizeof(dx9_sm2_at[0]) == DX9VS_Count + DX9PS_Sm2Count) ? 1 : -1];

static IDirect3DVertexShader9 *vs[DX9VS_Count];
static IDirect3DPixelShader9 *ps[DX9PS_Sm2Count];

bool dx9_shaders_init(IDirect3DDevice9 *device, int model)
{
	const dx9_dxbc_word *words = model == 2 ? dx9_sm2_words : dx9_sm3_words;
	const unsigned short *at = model == 2 ? dx9_sm2_at : dx9_sm3_at;
	const int count = model == 2 ? DX9PS_Sm2Count : DX9PS_Count;
	int i;
	dx9_shaders_term();
	for (i = 0; i < DX9VS_Count; i++)
		if (FAILED(IDirect3DDevice9_CreateVertexShader(device, &words[at[i]], &vs[i])))
		{
			vs[i] = NULL;
			ERROR_LOG(RENDERER, "DX9: vertex shader %d of model %d refused\n", i, model);
			dx9_shaders_term();
			return false;
		}
	for (i = 0; i < count; i++)
		if (FAILED(IDirect3DDevice9_CreatePixelShader(device, &words[at[DX9VS_Count + i]], &ps[i])))
		{
			ps[i] = NULL;
			ERROR_LOG(RENDERER, "DX9: pixel shader %d of model %d refused\n", i, model);
			dx9_shaders_term();
			return false;
		}
	NOTICE_LOG(RENDERER, "DX9: %d shaders of model %d, the core's\n", DX9VS_Count + count, model);
	return true;
}

void dx9_shaders_term(void)
{
	int i;
	for (i = 0; i < DX9VS_Count; i++)
		DX9_SHADER_RELEASE(vs[i]);
	for (i = 0; i < DX9PS_Sm2Count; i++)
		DX9_SHADER_RELEASE(ps[i]);
}

IDirect3DPixelShader9 *dx9_shaders_ps(int which)
{
	return ps[which];
}

IDirect3DVertexShader9 *dx9_shaders_vs(int which)
{
	return vs[which];
}
