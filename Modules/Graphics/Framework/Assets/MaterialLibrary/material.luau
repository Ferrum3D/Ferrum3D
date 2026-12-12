--!strict

local Specializer = require("@engine/specializer")
local TechniqueContext = require("@engine/technique")
local Pipeline = require("@engine/pipeline")

local Material = {}
Material.__index = Material

-- How the material shaders compute the coordinates of a texture. Texture feedback reconstructs the same coordinates to
-- stream the tiles the material samples, so shaders must follow Shaders/Materials/TextureMapping.hlsli.
export type TextureMapping = {
    -- "Texcoord" (default) samples a mesh UV set; "Triplanar" projects world positions along X, Y and Z.
    projection: string?,
    uvSet: number?,
    -- A Vector parameter that transforms the coordinates as uv * xy + zw.
    uvTransform: string?,
}

export type Parameter = { type: string, scope: string, default: { number }?, mapping: TextureMapping? }

export type Material = typeof(setmetatable(
    {} :: {
        name: string,
        specializers: { [string]: Specializer.Specializer },
        techniques: { [string]: { [string]: TechniqueContext.TechniqueDesc } },
        parameters: { [string]: Parameter },
    },
    Material
))

function Material.new(name: string): Material
    local self = setmetatable({
        name = name,
        specializers = {},
        techniques = {},
        parameters = {},
    }, Material)

    return self
end

function Material.specBool(
    self: Material,
    name: string,
    default: boolean
): string
    local specializer = Specializer.new({ 0, 1 }, if default then 1 else 0)
    self.specializers[name] = specializer
    return name
end

function Material.specInt(
    self: Material,
    name: string,
    values: { number },
    default: number
): string
    local specializer = Specializer.new(values, default)
    self.specializers[name] = specializer
    return name
end

function Material.parameter(self: Material, name: string, typeName: string, scope: string, default: { number }?)
    assert(typeName == "Scalar" or typeName == "Vector" or typeName == "Texture2D")
    assert(scope == "Material" or scope == "Instance")
    assert(self.parameters[name] == nil)
    self.parameters[name] = { type = typeName, scope = scope, default = default }
end

function Material.texture(self: Material, name: string, scope: string, mapping: TextureMapping?)
    if mapping then
        assert(mapping.projection == nil or mapping.projection == "Texcoord" or mapping.projection == "Triplanar")
    end

    self:parameter(name, "Texture2D", scope)
    self.parameters[name].mapping = mapping
end

local function makeTechniqueKey(specializerNames: { string }, values: { [string]: number }): string
    local orderedValues = {} :: { string }
    for _, name in ipairs(specializerNames) do
        table.insert(orderedValues, `{name}={values[name]}`)
    end

    return table.concat(orderedValues, ";")
end

function Material.technique(
    self: Material,
    role: TechniqueContext.TechniqueRole,
    f: (TechniqueContext.TechniqueDesc, TechniqueContext.TechniqueContext) -> boolean
)
    local specializers = {} :: { Specializer.Specializer }
    local specializerNames = {} :: { string }
    for name, specializer in self.specializers do
        table.insert(specializers, specializer)
        table.insert(specializerNames, name)
    end
    table.sort(specializerNames)
    table.clear(specializers)
    for _, name in specializerNames do
        table.insert(specializers, self.specializers[name])
    end

    local specializerCount = #specializers
    self.techniques[role] = self.techniques[role] or {}

    local specializerValues = {} :: { [string]: number }
    local function traverseVariants(specializerIndex: number)
        if specializerIndex > specializerCount then
            local techniqueContext = TechniqueContext.new(specializerValues)
            local techniqueDesc: TechniqueContext.TechniqueDesc = {
                role = role,
                kind = if role == "SurfaceEvaluate" or role == "DeferredShade" then "Compute" else "Graphics",
                shaderDefines = {},

            }

            if techniqueDesc.kind == "Graphics" then
                techniqueDesc.renderTargetFormats = {}
                techniqueDesc.depthTargetFormat = "Undefined"
                techniqueDesc.rasterization = Pipeline.RasterizationState.fillNoCull()
                techniqueDesc.depthStencil = Pipeline.DepthStencilState.disabled()
                techniqueDesc.blend = Pipeline.BlendState.disabled()
            end

            local isValidTechnique = f(techniqueDesc, techniqueContext)
            if isValidTechnique then
                local techniqueKey = makeTechniqueKey(specializerNames, specializerValues)
                self.techniques[role][techniqueKey] = techniqueDesc
            end
            return
        end

        local specializer = specializers[specializerIndex]
        local specializerName = specializerNames[specializerIndex]
        for _, value in ipairs(specializer.values) do
            specializerValues[specializerName] = value
            traverseVariants(specializerIndex + 1)
        end
    end

    traverseVariants(1)
end

return Material
