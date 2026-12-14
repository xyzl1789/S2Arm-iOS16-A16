#version 450
// 变换反馈夹具（t_replay_xfb.c）按捕获量画：第 i 个顶点画成第 32 行第 i 列的一个红点，红点个数 = GPU 给的顶点数
layout(location = 0) out vec4 vColor;
void main() { gl_Position = vec4(-1.0 + (2.0 * float(gl_VertexIndex) + 1.0) / 64.0, 0.0, 0.0, 1.0); gl_PointSize = 1.0; vColor = vec4(1.0, 0.0, 0.0, 1.0); }
