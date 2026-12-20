#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the ScarletNX contributors
"""Rebuild the embedded FSR 3.1 SPIR-V (src/nx/gpu/vk/fsr3_spv.h) from shaders/fsr3.

Needs glslang, found as build-fsr1-shader.py finds it, or given with --glslang. The checked-in header is the compiled
shaders, so normal and cross builds need no shader compiler.
"""

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
import importlib.util

spec = importlib.util.spec_from_file_location('fsr1', Path(__file__).with_name('build-fsr1-shader.py'))
fsr1 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fsr1)

# AMD's permutation: HDR colour, motion vectors at render size without jitter, depth 0 near and 1 far, no sharpening,
# fp32, Lanczos computed. The first eight are AMD's base arguments (CMakeCompileFSR3UpscalerShaders.txt)
OPTIONS = {
    'FFX_GPU': 1,
    'FFX_GLSL': 1,
    'FFX_HALF': 0,
    'FFX_FSR3UPSCALER_OPTION_UPSAMPLE_SAMPLERS_USE_DATA_HALF': 0,
    'FFX_FSR3UPSCALER_OPTION_ACCUMULATE_SAMPLERS_USE_DATA_HALF': 0,
    'FFX_FSR3UPSCALER_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF': 1,
    'FFX_FSR3UPSCALER_OPTION_POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF': 0,
    'FFX_FSR3UPSCALER_OPTION_UPSAMPLE_USE_LANCZOS_TYPE': 2,
    'FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE': 0,
    'FFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT': 1,
    'FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS': 1,
    'FFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS': 0,
    'FFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH': 0,
    'FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING': 0,
}
PASSES = ['prepare_inputs', 'luma_pyramid', 'shading_change_pyramid', 'shading_change', 'prepare_reactivity',
          'luma_instability', 'accumulate']


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--glslang', help='glslangValidator to use')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    source = root / 'src/nx/gpu/vk/shaders/fsr3'
    tools = sorted((root / '.cache/tools').glob(f'glslang-{fsr1.GLSLANG_VERSION}/bin/glslang*.exe'))
    glslang = args.glslang or (str(tools[0]) if tools else shutil.which('glslangValidator'))
    if not glslang:
        raise SystemExit(f'glslangValidator not found: unpack glslang {fsr1.GLSLANG_VERSION} into .cache/tools')
    files = {'fsr3_mv_spv': 'fsr3_mv.comp', 'fsr3_object_spv': 'fsr3_object.frag',
             'fsr3_sharpen_spv': 'fsr3_sharpen.comp'}
    files.update({f'fsr3_{p}_spv': f'ffx_fsr3upscaler_{p}_pass.glsl' for p in PASSES})
    text = ('/* SPDX-License-Identifier: GPL-3.0-or-later\n   Copyright 2026 the ScarletNX contributors\n'
            '   Generated from shaders/fsr3 by scripts/build-fsr3-shader.py. AMD FSR 3.1.4, MIT, see shaders/fsr3.\n'
            '   Do not edit. */\n#ifndef SNX_FSR3_SPV_H\n#define SNX_FSR3_SPV_H\n#include <stdint.h>\n')
    with tempfile.TemporaryDirectory() as temp:
        for name, file in files.items():
            binary = Path(temp) / f'{name}.spv'
            subprocess.run([glslang, '-V', '-S', 'frag' if file.endswith('.frag') else 'comp', '--target-env', 'vulkan1.3', '-g0', '-I.',
                            *(f'-D{k}={v}' for k, v in OPTIONS.items()), '-o', str(binary), file],
                           cwd=source, check=True)
            text += fsr1.array(name, fsr1.words(binary.read_bytes()))
    (root / 'src/nx/gpu/vk/fsr3_spv.h').write_text(text + '#endif\n', newline='\n')


if __name__ == '__main__':
    main()
