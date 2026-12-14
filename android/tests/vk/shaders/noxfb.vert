#version 450
// 变换反馈夹具（t_replay_xfb.c）：不声明 Xfb 的顶点着色器。捕获开着时用它画一笔：后端必须照画、不开始捕获
//   （规范 VUID-vkCmdBeginTransformFeedbackEXT-None-04128；Adreno 830 原厂驱动在这种管线上开始捕获会崩）
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec4 aColor;
layout(location = 0) out vec4 vColor;
void main() { gl_Position = aPos; vColor = aColor; }
