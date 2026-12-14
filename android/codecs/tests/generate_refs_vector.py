#!/usr/bin/env python3
# 门禁手动：辅助脚本（用例生成器），用 FFmpeg/libx264 重新生成 vectors/refs/ 夹具，门禁只读已提交码流，本身不是单测
"""Explicit, network-free generation of the reference-count fixture (requires FFmpeg/libx264).

The stream mimics an encoder whose real max_num_ref_frames is small while most P
pictures use the sliding window and some use adaptive marking (MMCO 1). With
MaxFrameNum 16, a decoder configured for 16 reference frames keeps pictures the
encoder already slid out; after a frame_num wrap one of them shares the current
frame_num and libavc stops evicting (ERROR_UNAVAIL_PICBUF_T). x264 itself emits
no MMCO for ref=1/bframes=0, so MMCO 1 (difference_of_pic_nums_minus1=0, i.e.
drop the previous picture, which ref=1 never references again) is inserted into
selected slice headers. The CABAC slice data is byte aligned, so only the header
bits and the cabac_alignment_one_bits change. The expected pixels come from the
independent FFmpeg decoder and must equal FFmpeg's decode of the unmodified stream.
A second fixture (mmco-under) checks the correction of an underestimate: real
max_num_ref_frames is 2, but the first pictures drop the previous picture with MMCO 1
so only one reference is ever held and the probe settles at 1. A non-IDR I picture
with MMCO 5 then starts a ref=2 run (sliding window, P pictures referencing both
previous pictures); the reference count rises to 2 within the same IDR period, and a
decoder still configured for 1 has lost the picture that ref_idx 1 points at.
The mathematical source pattern and generated bitstream are dedicated to CC0.
"""
import hashlib
import json
import re
import subprocess
import tempfile
from pathlib import Path
from native_test import nals, rbsp_bits, read_ue, ue_bits, rbsp_bytes

HERE = Path(__file__).resolve().parent
NAME, W, H, COUNT, KEYINT, START, EVERY = 'mmco-wrap', 128, 96, 64, 32, 2, 5


def sha(data): return hashlib.sha256(data).hexdigest()
def command(args): return subprocess.run(args, check=True, capture_output=True)
def se_bits(v): return ue_bits(2 * v - 1 if v > 0 else -2 * v)
def read_se(b, p):
    v, p = read_ue(b, p)
    return ((v + 1) // 2 if v & 1 else -(v // 2)), p


def picked(index): return (index % KEYINT) >= START and (index % KEYINT - START) % EVERY == 0


# MMCO1 插入选中的 P 帧 slice 头；single=True 时同时写 num_ref_idx_active_override=1 / l0_active_minus1=0（换成 ref=2 的 PPS 后仍只用 1 个参考）
def inject(data, pick=picked, single=False):
    out = bytearray(); frame_bits = None; index = -1; marked = []
    for _, v in nals(data):
        t = v[0] & 31
        if t == 7:
            b = rbsp_bits(v); p = 24
            for _ in range(4): _, p = read_ue(b, p)
            p += 2; f, p = read_ue(b, p); poc, p = read_ue(b, p)
            assert poc == 2, 'bframes=0 must give POC type 2'
            frame_bits = f + 4
        if t in (1, 5):
            index += 1
            if index % KEYINT == 0: assert t == 5
        if t == 1 and pick(index):
            b = rbsp_bits(v); p = 0; h = ''
            mb, p = read_ue(b, p); st, p = read_ue(b, p); pps, p = read_ue(b, p)
            assert mb == 0 and st % 5 == 0 and v[0] >> 5
            h += ue_bits(mb) + ue_bits(st) + ue_bits(pps) + b[p:p + frame_bits]; p += frame_bits
            override = b[p]; p += 1
            if override == '1': x, p = read_ue(b, p)
            if single: assert override == '0' or x == 0; h += '1' + ue_bits(0)
            else: h += override + (ue_bits(x) if override == '1' else '')
            assert b[p] == '0'; h += '0'; p += 1          # ref_pic_list_modification_flag_l0
            assert b[p] == '0'; p += 1                    # adaptive_ref_pic_marking_mode_flag
            h += '1' + ue_bits(1) + ue_bits(0) + ue_bits(0)
            ci, p = read_ue(b, p); h += ue_bits(ci)
            qp, p = read_se(b, p); h += se_bits(qp)
            dd, p = read_ue(b, p); h += ue_bits(dd)
            if dd != 1:
                a, p = read_se(b, p); c, p = read_se(b, p); h += se_bits(a) + se_bits(c)
            while p % 8: assert b[p] == '1'; p += 1
            h += '1' * ((-(len(h) + 8)) % 8)
            v = bytes([v[0]]) + rbsp_bytes(h + b[p:])
            marked.append(index)
        out += b'\0\0\0\1' + v
    return bytes(out), marked


# IDR slice（I）改写成非 IDR、带 MMCO5（全部参考作废、本帧帧号此后按 0 算）：帧号换成接在前一段之后的值，去掉 idr_pic_id，
#   参考标记由 IDR 两位换成 adaptive=1 + MMCO5 + 结束；slice 数据（CABAC、字节对齐）原样
def idr_to_mmco5(v, frame_bits, frame_num):
    b = rbsp_bits(v); p = 0
    mb, p = read_ue(b, p); st, p = read_ue(b, p); pps, p = read_ue(b, p)
    assert v[0] & 31 == 5 and v[0] >> 5 and mb == 0 and st % 5 == 2
    assert int(b[p:p + frame_bits], 2) == 0; p += frame_bits
    _, p = read_ue(b, p)                                   # idr_pic_id
    assert b[p:p + 2] == '00'; p += 2                      # no_output_of_prior_pics / long_term_reference
    h = ue_bits(mb) + ue_bits(st) + ue_bits(pps) + format(frame_num, '0%db' % frame_bits) + '1' + ue_bits(5) + ue_bits(0)
    qp, p = read_se(b, p); h += se_bits(qp)
    dd, p = read_ue(b, p); h += ue_bits(dd)
    if dd != 1:
        a, p = read_se(b, p); c, p = read_se(b, p); h += se_bits(a) + se_bits(c)
    while p % 8: assert b[p] == '1'; p += 1
    h += '1' * ((-(len(h) + 8)) % 8)
    return bytes([(v[0] & 0xe0) | 1]) + rbsp_bytes(h + b[p:])


def picture_info(path):
    trace = command(['ffmpeg', '-v', 'verbose', '-i', str(path), '-c:v', 'copy', '-bsf:v', 'trace_headers', '-f', 'null', '-']).stderr.decode()
    fields = {key: int(value) for key, value in re.findall(r'\]\s+\d+\s+([a-z0-9_]+)\s+[01]+\s+=\s+(-?\d+)', trace)}
    keys = ['chroma_format_idc', 'log2_max_frame_num_minus4', 'pic_order_cnt_type', 'log2_max_pic_order_cnt_lsb_minus4', 'frame_mbs_only_flag', 'direct_8x8_inference_flag', 'entropy_coding_mode_flag', 'bottom_field_pic_order_in_frame_present_flag', 'num_ref_idx_l0_default_active_minus1', 'num_ref_idx_l1_default_active_minus1', 'weighted_pred_flag', 'weighted_bipred_idc', 'pic_init_qp_minus26', 'chroma_qp_index_offset', 'second_chroma_qp_index_offset', 'deblocking_filter_control_present_flag', 'constrained_intra_pred_flag', 'redundant_pic_cnt_present_flag', 'transform_8x8_mode_flag']
    info = {key: fields.get(key, 0) for key in keys}; info['chroma_format_idc'] = fields.get('chroma_format_idc', 1)
    return fields, info


UNDER, LOW = 'mmco-under', 8


# 先低估、后超过定值：前 LOW 帧 ref=1 编码、每个 P 帧 MMCO1 删上一帧（真实 max_num_ref_frames=2 下也只持有 1 个参考 → 探测定值 1）；
#   其后 ref=2 编码的一段，开头 IDR 改成非 IDR + MMCO5 接上，滑窗持有 2 个参考、P 帧引用前两帧（奇偶帧亮度反相，ref_idx 1 是最佳参考）。
#   期望像素是 FFmpeg 对成品的解码，且必须等于两段原始编码各自的 FFmpeg 解码拼接
def under(version, target, tmp):
    raw = Path(tmp) / 'under.yuv'; size = W * H * 3 // 2
    pattern = (f'nullsrc=s={W}x{H}:r=30,geq=lum=if(mod(N\\,2)\\,235-mod(X+Y+N*3\\,200)\\,16+mod(X+Y+N*3\\,200))'
               ':cb=if(mod(N\\,2)\\,200-mod(X+N*2\\,70)\\,60+mod(X+N*2\\,70)):cr=if(mod(N\\,2)\\,190-mod(Y+N*2\\,80)\\,70+mod(Y+N*2\\,80))')
    command(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', pattern, '-frames:v', str(KEYINT), '-pix_fmt', 'yuv420p', '-f', 'rawvideo', '-y', str(raw)])
    frames = raw.read_bytes(); parts = []; logs = []
    for name, ref, a, b in (('low', 1, 0, LOW), ('high', 2, LOW, KEYINT)):
        src = Path(tmp) / (name + '.yuv'); src.write_bytes(frames[a * size:b * size]); out = Path(tmp) / (name + '.h264')
        params = f'aud=1:repeat-headers=1:slices=1:ref={ref}:bframes=0:cabac=1:keyint=250:min-keyint=250:weightp=0:scenecut=0:threads=1'
        log = command(['ffmpeg', '-hide_banner', '-f', 'rawvideo', '-pixel_format', 'yuv420p', '-video_size', f'{W}x{H}', '-framerate', '30', '-i', str(src),
                       '-c:v', 'libx264', '-preset', 'medium', '-x264-params', params, '-f', 'h264', '-y', str(out)])
        logs.append(f'# {name}: frames {a}..{b - 1}, -x264-params {params}\n' + log.stderr.decode().replace(str(src), f'<{name}.yuv>').replace(str(out), f'<{name}.h264>'))
        parts.append(out)
    low, marked = inject(parts[0].read_bytes(), pick=lambda index: index > 0, single=True)
    high = parts[1].read_bytes()
    sets = {v[0] & 31: v for _, v in nals(high) if v[0] & 31 in (7, 8)}
    frame_bits = picture_info(parts[1])[0]['log2_max_frame_num_minus4'] + 4
    data = bytearray()
    for _, v in nals(low): data += b'\0\0\0\1' + sets.get(v[0] & 31, v)
    first = True
    for _, v in nals(high):
        if v[0] & 31 in (7, 8): continue
        if v[0] & 31 == 5: assert first; v = idr_to_mmco5(v, frame_bits, LOW % (1 << frame_bits)); first = False
        data += b'\0\0\0\1' + v
    data = bytes(data); path = target / (UNDER + '.h264'); path.write_bytes(data)
    (target / (UNDER + '.encoder.txt')).write_text('\n'.join(logs))
    decode = lambda p: command(['ffmpeg', '-v', 'error', '-threads', '1', '-i', str(p), '-pix_fmt', 'yuv420p', '-f', 'rawvideo', '-']).stdout
    golden = decode(path)
    assert len(golden) == KEYINT * size and golden == decode(parts[0]) + decode(parts[1]), 'splice changed decoded pixels'
    fields, info = picture_info(path)
    assert fields['max_num_ref_frames'] == 2 and fields['num_ref_idx_l0_default_active_minus1'] == 1
    positions = [off for off, v in nals(data) if v[0] & 31 == 9] + [len(data)]
    assert len(positions) == KEYINT + 1
    # 游戏侧驱动参考表的期望：按真实 max_num_ref_frames=2 走规范的标记过程（滑窗 / MMCO1 删上一帧 / MMCO5 全作废），记每帧之前持有的参考帧数
    rows = []; held = 0
    for i, (a, b) in enumerate(zip(positions, positions[1:])):
        frame = golden[i * size:(i + 1) * size]
        planes = [frame[:W * H], frame[W * H:W * H * 5 // 4], frame[W * H * 5 // 4:]]
        slices = [v for _, v in nals(data[a:b]) if v[0] & 31 in (1, 5)]
        idr = slices[0][0] & 31 == 5
        if idr: held = 0
        rows.append(dict(offset=a, length=b - a, decode_index=i, idr=idr, mmco=1 if i in marked else 5 if i == LOW else 0, dpb_ref_frames=held, planes_sha256=[sha(p) for p in planes]))
        assert slices[0][0] & 0x60
        held = 1 if i in marked or i == LOW else min(held + 1, 2)
    manifest = dict(file=path.name, width=W, height=H, sha256=sha(data), source='Original mathematical pattern (alternating-parity variant) in generate_refs_vector.py', license='CC0-1.0',
                    encoder_version=version, encoder_parameters=f'frames 0..{LOW - 1} ref=1, frames {LOW}..{KEYINT - 1} ref=2; see {UNDER}.encoder.txt', max_num_ref_frames=2,
                    mmco_inserted=f'MMCO1 diff_minus1=0 on P frames 1..{LOW - 1} (with num_ref_idx_active_override=1, l0_active_minus1=0); frame {LOW} IDR rewritten as non-IDR I with MMCO5, frame_num {LOW}',
                    reference='FFmpeg software H.264, threads=1, native decoder (no hardware); equals the concatenated decodes of the two unmodified encodes',
                    picture_info=info, frames=rows)
    path.with_suffix('.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(UNDER, len(data), 'bytes', 'mmco1 frames', marked, 'mmco5 frame', LOW, flush=True)


def main():
    version = command(['ffmpeg', '-version']).stdout.decode()
    target = HERE / 'vectors' / 'refs'; target.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        raw = Path(tmp) / 'source.yuv'; plain = Path(tmp) / 'plain.h264'
        pattern = f'nullsrc=s={W}x{H}:r=30,geq=lum=mod(X+Y+N*13\\,220)+16:cb=80+mod(X+N*5\\,70):cr=90+mod(Y+N*7\\,80)'
        command(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', pattern, '-frames:v', str(COUNT), '-pix_fmt', 'yuv420p', '-f', 'rawvideo', '-y', str(raw)])
        params = f'aud=1:repeat-headers=1:slices=1:ref=1:bframes=0:cabac=1:keyint={KEYINT}:min-keyint={KEYINT}:weightp=0:scenecut=0:threads=1'
        encoded = command(['ffmpeg', '-hide_banner', '-f', 'rawvideo', '-pixel_format', 'yuv420p', '-video_size', f'{W}x{H}', '-framerate', '30', '-i', str(raw),
                           '-frames:v', str(COUNT), '-c:v', 'libx264', '-preset', 'medium', '-x264-params', params, '-f', 'h264', '-y', str(plain)])
        data, marked = inject(plain.read_bytes())
        path = target / (NAME + '.h264'); path.write_bytes(data)
        (target / (NAME + '.encoder.txt')).write_text(encoded.stderr.decode().replace(str(raw), '<source.yuv>').replace(str(plain), path.name))
        decode = lambda p: command(['ffmpeg', '-v', 'error', '-threads', '1', '-i', str(p), '-pix_fmt', 'yuv420p', '-f', 'rawvideo', '-']).stdout
        golden = decode(path)
        assert golden == decode(plain), 'MMCO insertion changed decoded pixels'
        fields, info = picture_info(path)
        assert fields['log2_max_frame_num_minus4'] == 0 and fields['max_num_ref_frames'] == 1
        positions = [off for off, v in nals(data) if v[0] & 31 == 9] + [len(data)]
        rows = []
        size = W * H * 3 // 2
        # 游戏侧驱动参考表的期望：按真实 max_num_ref_frames=1 走规范的标记过程（滑窗 / 插入的 MMCO1 删上一帧），记每帧之前持有的参考帧数
        held = 0
        for i, (a, b) in enumerate(zip(positions, positions[1:])):
            frame = golden[i * size:(i + 1) * size]
            planes = [frame[:W * H], frame[W * H:W * H * 5 // 4], frame[W * H * 5 // 4:]]
            slices = [v for _, v in nals(data[a:b]) if v[0] & 31 in (1, 5)]
            idr = slices[0][0] & 31 == 5
            if idr: held = 0
            rows.append(dict(offset=a, length=b - a, decode_index=i, idr=idr, mmco=i in marked, dpb_ref_frames=held, planes_sha256=[sha(p) for p in planes]))
            if slices[0][0] & 0x60: held = held if i in marked else min(held + 1, 1)
        manifest = dict(file=path.name, width=W, height=H, sha256=sha(data), source='Original mathematical pattern in generate_vectors.py', license='CC0-1.0',
                        encoder_version=version, encoder_parameters=params, max_num_ref_frames=1, mmco_inserted=f'MMCO1 diff_minus1=0 on P index%{KEYINT}>={START} step {EVERY}',
                        reference='FFmpeg software H.264, threads=1, native decoder (no hardware); equals decode of the stream before MMCO insertion',
                        picture_info=info, frames=rows)
        path.with_suffix('.json').write_text(json.dumps(manifest, indent=2) + '\n')
        print(NAME, len(data), 'bytes', 'mmco frames', marked, flush=True)
        under(version, target, tmp)


if __name__ == '__main__': main()
