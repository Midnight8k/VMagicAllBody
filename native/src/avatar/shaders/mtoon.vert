#version 330 core
// Skinned MToon vertex stage. Also extrudes the inverted-hull outline when u_outline is set.

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_joints;
layout(location = 4) in vec4 a_weights;

layout(std140) uniform Joints
{
    mat4 u_joints[256];
};

uniform bool u_skinned;
uniform mat4 u_model;    // node world matrix for unskinned meshes
uniform mat4 u_viewProj;
uniform mat4 u_view;

uniform bool u_outline;
uniform int u_outlineMode; // 1 = world coordinates, 2 = screen coordinates
uniform float u_outlineWidth;
uniform bool u_hasOutlineWidthTex;
uniform sampler2D u_outlineWidthTex;
uniform vec4 u_outlineWidthST; // offset.xy, scale.zw
uniform float u_aspect;

out vec3 v_worldPos;
out vec3 v_normal;
out vec2 v_uv;

void main()
{
    mat4 skin = u_model;
    if (u_skinned) {
        float total = a_weights.x + a_weights.y + a_weights.z + a_weights.w;
        vec4 w = total > 1e-6 ? a_weights / total : vec4(1.0, 0.0, 0.0, 0.0);
        skin = w.x * u_joints[int(a_joints.x)] + w.y * u_joints[int(a_joints.y)]
             + w.z * u_joints[int(a_joints.z)] + w.w * u_joints[int(a_joints.w)];
    }
    vec4 world = skin * vec4(a_position, 1.0);
    vec3 normal = normalize(mat3(skin) * a_normal);
    v_uv = a_uv;

    if (u_outline) {
        float width = u_outlineWidth;
        if (u_hasOutlineWidthTex)
            width *= textureLod(u_outlineWidthTex, a_uv * u_outlineWidthST.zw + u_outlineWidthST.xy, 0.0).r;
        if (u_outlineMode == 1) {
            world.xyz += normal * width;
            gl_Position = u_viewProj * world;
        } else {
            vec4 clip = u_viewProj * world;
            vec2 dir = (mat3(u_view) * normal).xy;
            dir = length(dir) > 1e-6 ? normalize(dir) : vec2(0.0);
            dir.x /= u_aspect;
            clip.xy += dir * width * clip.w;
            gl_Position = clip;
        }
    } else {
        gl_Position = u_viewProj * world;
    }
    v_worldPos = world.xyz;
    v_normal = normal;
}
