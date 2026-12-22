/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
 *
 * This file is part of cuems-videocomposer.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef VIDEOCOMPOSER_SWSCOLOR_H
#define VIDEOCOMPOSER_SWSCOLOR_H

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

namespace videocomposer {

// swscale row for a clip's YUV matrix. A clip that does not say, or says one swscale has no row for, is
// BT.709, as in the shaders of the hardware path.
inline int swsMatrixFor(AVColorSpace space) {
    switch (space) {
        case AVCOL_SPC_FCC: return SWS_CS_FCC;
        case AVCOL_SPC_BT470BG:
        case AVCOL_SPC_SMPTE170M: return SWS_CS_ITU601;
        case AVCOL_SPC_SMPTE240M: return SWS_CS_SMPTE240M;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL: return SWS_CS_BT2020;
        default: return SWS_CS_ITU709;
    }
}

// Gives a YUV to RGB context the clip's matrix and range; on its own swscale takes every clip as BT.601.
// frame is the first one to convert, container the stream's parameters for what the frame does not say.
inline void setSwsSourceColor(SwsContext* ctx, const AVFrame& frame, const AVCodecParameters* container) {
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(frame.format));
    if (!ctx || !desc || (desc->flags & AV_PIX_FMT_FLAG_RGB) || desc->nb_components < 3) {
        return;  // RGB and grey have no matrix
    }
    AVColorSpace space = frame.colorspace;
    AVColorRange range = frame.color_range;
    if (container) {
        if (space == AVCOL_SPC_UNSPECIFIED) space = container->color_space;
        if (range == AVCOL_RANGE_UNSPECIFIED) range = container->color_range;
    }
    int *srcTable, *dstTable;
    int srcFull, dstFull, brightness, contrast, saturation;
    if (sws_getColorspaceDetails(ctx, &srcTable, &srcFull, &dstTable, &dstFull, &brightness, &contrast,
                                 &saturation) < 0) {
        return;
    }
    if (range == AVCOL_RANGE_JPEG) srcFull = 1;  // already set for the yuvj formats
    sws_setColorspaceDetails(ctx, sws_getCoefficients(swsMatrixFor(space)), srcFull, dstTable, dstFull,
                             brightness, contrast, saturation);
}

}  // namespace videocomposer

#endif  // VIDEOCOMPOSER_SWSCOLOR_H
