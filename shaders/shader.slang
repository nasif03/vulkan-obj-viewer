struct VSInput {
    float3 pos;
    float3 normal;
    float2 uv;
};

Sampler2D textures[];

struct ShaderData {
    float4x4 projection;
    float4x4 view;
    float4x4 model;
    float4 lightPos;
};

struct VSOutput {
    float4 pos : SV_Position;
    float3 normal;
    float2 uv;
    float3 factor;
    float3 lightVec;
    float3 viewVec;
    uint32_t instanceIndex;
};

[shader("vertex")]
VSOutput vmain(VSInput input, uniform ShaderData *shaderData, uint instanceIndex: SV_VulkanInstanceID) {
    VSOutput output;
    float4x4 modelMat = shaderData->model;
    output.normal = mul((float3x3)mul(shaderData->view, modelMat), input.normal);
    output.uv = input.uv;
    output.pos = mul(shaderData->projection, mul(shaderData->view, mul(modelMat, float4(input.pos.xyz, 1.0))));
    output.factor = 1.0f;
    output.instanceIndex = instanceIndex;
    // Calculate view vectors required for lighting
    float4 fragPos = mul(mul(shaderData->view, modelMat), float4(input.pos.xyz, 1.0));
    output.lightVec = shaderData->lightPos.xyz - fragPos.xyz;
    output.viewVec = -fragPos.xyz;
    return output;
}

[shader("fragment")]
float4 fmain(VSOutput input) {
    // Phong lighting
    float3 N = normalize(input.normal);
    float3 L = normalize(input.lightVec);
    float3 V = normalize(input.viewVec);
    float3 R = reflect(-L, N);
    float3 diffuse = max(dot(N, L), 0.0025);
    float3 specular = pow(max(dot(R, V), 0.0), 16.0) * 0.75;
    // Sample from texture
    float3 color = textures[NonUniformResourceIndex(input.instanceIndex)].Sample(input.uv).rgb * input.factor;
    return float4(diffuse * color.rgb + specular, 1.0);
}