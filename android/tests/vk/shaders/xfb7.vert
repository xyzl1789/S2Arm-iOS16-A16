#version 450
// 变换反馈夹具（t_replay_xfb.c）：每个顶点往捕获槽 0 写一项 (顶点号, 7, 0, 1)；7 区分两个程序（同通道换管线）
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec4 aColor;
layout(location = 0) out vec4 vColor;
layout(location = 1, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 16) out vec4 cap;
void main() { gl_Position = aPos; vColor = aColor; cap = vec4(float(gl_VertexIndex), 7.0, 0.0, 1.0); }
