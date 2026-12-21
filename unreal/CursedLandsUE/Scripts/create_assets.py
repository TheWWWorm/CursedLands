"""Creates the prototype's only authored assets: the base materials (and the HUD face material), the
wind parameter collection and an empty startup level. Everything else is built at runtime from the player's
original files. Run headless from the project folder:

  UnrealEditor-Cmd.exe CursedLandsUE.uproject -run=pythonscript -script=Scripts/create_assets.py

To regenerate only M_EIGrass using the existing MPC_EIWind, append
-EIGrassMaterialOnly. Back up the previous asset before replacing it. To regenerate the arena HUD's
figure, portrait and flame materials, append -EIArenaUiMaterialsOnly. To regenerate the two water materials
using the existing MPC_EIWeather, append -EIWaterMaterialsOnly. To regenerate
the lit figure variants, append -EIFigureMaterialsOnly. To regenerate only the glow outline (M_EIOutline, CL-543),
append -EIOutlineMaterialOnly. To rebuild the sun and local terrain shadow function only, append -EILandShadowOnly.
To regenerate the terrain material and its mound instance with the existing weather collection, append -EITerrainMaterialOnly.

Re-running without a targeted flag replaces all materials. After building the project module, generate
its source-only arena surround meshes once (and after source mesh changes):

  UnrealEditor-Cmd.exe CursedLandsUE.uproject -run=EIImport -EIArenaMeshes

This second command uses authored geometry only and never opens original archives.
"""
import unreal

MEL = unreal.MaterialEditingLibrary
ASSETS = unreal.EditorAssetLibrary
TOOLS = unreal.AssetToolsHelpers.get_asset_tools()
FOLDER = "/Game/EI"
DEFAULT_TEXTURE = "/Engine/EngineResources/DefaultTexture.DefaultTexture"


def fresh_material(name):
    path = f"{FOLDER}/{name}"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    return TOOLS.create_asset(name, FOLDER, unreal.Material, unreal.MaterialFactoryNew())


def constant(material, value, x, y):
    node = MEL.create_material_expression(material, unreal.MaterialExpressionConstant, x, y)
    node.set_editor_property("r", value)
    return node


def mobile_switch(material, desktop, mobile_value, x, y):
    """The desktop input everywhere but on phones (ES3.1 / Vulkan mobile), where a constant takes its place: the
    ground's transitions, cliffs and relief cost 115 ms a frame on the Retroid Pocket 5 (records/android-rp5-2026-11-08.md)."""
    switch = MEL.create_material_expression(material, unreal.MaterialExpressionFeatureLevelSwitch, x, y)
    if isinstance(mobile_value, tuple):
        constant = MEL.create_material_expression(material, unreal.MaterialExpressionConstant4Vector, x - 150, y + 80)
        constant.set_editor_property("constant", unreal.LinearColor(*mobile_value))
    else:
        constant = MEL.create_material_expression(material, unreal.MaterialExpressionConstant, x - 150, y + 80)
        constant.set_editor_property("r", mobile_value)
    MEL.connect_material_expressions(desktop, "", switch, "Default")
    MEL.connect_material_expressions(constant, "", switch, "ES3_1")
    return switch


def mobile_constant(material, desktop, desktop_pin, value, x, y):
    """mobile_pick with a constant for phones (a number or a 3-vector tuple)."""
    if isinstance(value, tuple):
        constant = MEL.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, x - 150, y + 80)
        constant.set_editor_property("constant", unreal.LinearColor(*value, 1.0))
    else:
        constant = MEL.create_material_expression(material, unreal.MaterialExpressionConstant, x - 150, y + 80)
        constant.set_editor_property("r", value)
    return mobile_pick(material, desktop, desktop_pin, constant, "", x, y)


def mobile_pick(material, desktop, desktop_pin, mobile, mobile_pin, x, y):
    """One node's output on desktop, another's on phones: the ground's detail pass (five more samples and its relief
    per pixel) is skipped there, its colour and normal taken straight from the tiles (records/android-rp5-2026-11-08.md)."""
    switch = MEL.create_material_expression(material, unreal.MaterialExpressionFeatureLevelSwitch, x, y)
    MEL.connect_material_expressions(desktop, desktop_pin, switch, "Default")
    MEL.connect_material_expressions(mobile, mobile_pin, switch, "ES3_1")
    return switch


def land_marks(material, x, y):
    """The ground marks' DBuffer A under this pixel (rgb the mark's colour x its cover, a one minus the cover), none on
    phones: the land's emission is made from the marked ground (GitHub #293)."""
    marks = MEL.create_material_expression(material, unreal.MaterialExpressionDBufferTexture, x, y)
    bare = MEL.create_material_expression(material, unreal.MaterialExpressionConstant4Vector, x, y + 60)
    bare.set_editor_property("constant", unreal.LinearColor(0, 0, 0, 1))
    return mobile_pick(material, marks, "", bare, "", x + 200, y)


def texture_sample(material, x, y):
    node = MEL.create_material_expression(material, unreal.MaterialExpressionTextureSampleParameter2D, x, y)
    node.set_editor_property("parameter_name", "Tex")
    node.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
    return node


WIND = f"{FOLDER}/MPC_EIWind"
WEATHER = f"{FOLDER}/MPC_EIWeather"
ARENA_COLLECTION = f"{FOLDER}/MPC_EIArena"
CLASSIC_HERO_POSITIONS = tuple(f"HeroPosition{i}" for i in range(8))

# gfx.gd update_original under pt_mode: Godot's AgX (renderer tonemap_agx, allenwp_curve) with
# exposure 1.2 (AutoExposureBias), contrast 1.15, white 16.29 (ei::gfx::agxCurve); E the exposure.
# AUD-fa77ba0: AgX replaces the engine's tonemapper, as the remake's renderer applies it last: In is the HDR scene
# and B the engine's bloom, added before the curve as Godot adds its glow (glow_hdr_threshold 1.0, additive); the
# result is display-encoded sRGB. Both keep the buffer's pre-exposure, as the curve's input always had: that scale is
# part of the approved path-traced brightness (dividing it out darkened mid-tones by about a quarter). Before, the
# curve ran before the bloom and its output (at most about 0.83) never reached the bloom threshold: path-traced
# light did not glow.
PT_TONEMAP_HLSL = """
float3 c = max((In + B) * E, 0.0);
c = float3(dot(c, float3(0.544814746488245, 0.373787398372697, 0.0813978551390581)),
	dot(c, float3(0.140416948464053, 0.754137554567394, 0.105445496968552)),
	dot(c, float3(0.0888104196149096, 0.178871756420858, 0.732317823964232)));
const float cross = 0.18, shoulder = 0.82;
const float contrast = 1.15, toe = 0.63402, slope = 0.943, w = 298.46;
float3 s = c - cross;
float3 ss = slope * s;
s = ss * (1.0 + s / w) / (1.0 + ss / shoulder) + cross;
float3 t = pow(max(c, 1e-6), contrast);
t = t / (t + toe);
c = min(select(c < cross, t, s), 1.0);
c = float3(dot(c, float3(1.96488741169489, -0.855988495690215, -0.108898916004672)),
	dot(c, float3(-0.299313364904742, 1.32639796461980, -0.0270845997150571)),
	dot(c, float3(-0.164352742528393, -0.238183969428088, 1.40253671195648)));
c = saturate(c);
return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
"""


# ArenaPveField's TONE_MAPPER_FILMIC at white 1 (renderer tonemap_filmic, ei::gfx::arenaFilmic). In: scene light
# without exposure; E the exposure; the engine multiplies it back and adds no curve of its own.
ARENA_FILMIC_HLSL = """
float3 c = max(In * E, 0.0);
const float A = 0.88, B = 0.60, C = 0.10, D = 0.20, F0 = 0.01, F = 0.30;
c = (c * (A * c + C * B) + D * F0) / (c * (A * c + B) + D * F) - F0 / F;
const float white = (A + C * B + D * F0) / (A + B + D * F) - F0 / F;
return c / white / max(E, 1e-6);
"""


def arena_filmic():
    m = fresh_material("M_EIArenaFilmic")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_SCENE_COLOR_BEFORE_BLOOM)
    scene = MEL.create_material_expression(m, unreal.MaterialExpressionSceneTexture, -700, 0)
    scene.set_editor_property("scene_texture_id", unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    exposure = MEL.create_material_expression(m, unreal.MaterialExpressionEyeAdaptation, -700, 200)
    curve = custom_node(m, ARENA_FILMIC_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "In": (scene, "Color"), "E": (exposure, "")}, -400, 0, "EI arena filmic")
    MEL.connect_material_property(curve, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


# CL-543: the glow outline around the figures marked in custom depth (UEIFigureComponent::SetOutline, stencil 1
# under the pointer, 2 selected, 3 a village character with something to say; AEILever::SetOutline 1). A pixel outside a marked figure within Width pixels (at 1080 lines, scaled with the
# view) of one takes the mark's colour, strongest at the edge; where the marked figure is hidden behind scenery the
# ring shows at a third. PPI 14 is PostProcessInput0, 13 CustomDepth, 1 SceneDepth, 25 CustomStencil.
# CL-551 (owner: the ring shimmered and looked pixelated): it was drawn after tonemapping, behind TSR / DLSS, from a
# stencil rendered at the jittered internal resolution, so its edge jumped every frame and was upscaled in steps; and
# it was the strongest of three bands. It is drawn before depth of field now, ahead of the temporal upscaler that
# resolves it with the scene, and falls off in six steps instead of three: each of 16 directions finds its nearest
# mark among 6 steps, and the nearest of them sets the ring's strength.
OUTLINE_HLSL = """
// GitHub #341: drawn on AEIOrderMarks' quads over the marked figures' screen areas only, as a translucent surface
// blended over the scene (colour and opacity), so the rest of the view runs nothing and no full-view pass is added.
// Translucency applies pre-exposure to the colour; the blend keeps the scene's own (CL-813).
// CL-929: sampled neighbours need the platform-aware overload for mobile Vulkan too.
float2 uv = GetDefaultSceneTextureUV(Parameters, 25);
float w = max(1.0, Width * View.ViewSizeAndInvSize.y / 1080.0);
if (SceneTextureLookup(Parameters, uv, 25, false).r > 0.5) return float4(0.0, 0.0, 0.0, 0.0);
float2 inv = View.BufferSizeAndInvSize.zw;
float ring = 0.0;
float mark = 0.0;
float seen = 0.0;
float hits = 0.0;
// One ring on every renderer: drawn only near its figures, phones afford the desktop's 16 directions of 6 steps.
const int Dirs = 16;
const int Steps = 6;
[unroll] for (int i = 0; i < Dirs; ++i)
{
    float a = (i + 0.5) * 6.2831853 / Dirs;
    float2 d = float2(cos(a), sin(a));
    float found = 0.0;
    [unroll] for (int k = 1; k <= Steps; ++k)
    {
        float2 at = uv + d * (w * k / Steps) * inv;
        float s = SceneTextureLookup(Parameters, at, 25, false).r;
        if (s > 0.5 && found < 0.5)
        {
            found = 1.0;
            ring = max(ring, 1.0 - (k - 1.0) / Steps);
            mark = max(mark, s);
            seen += SceneTextureLookup(Parameters, at, 13, false).r <= SceneTextureLookup(Parameters, at, 1, false).r * 1.002 + 2.0 ? 1.0 : 0.35;
            hits += 1.0;
        }
    }
}
if (hits <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
float3 c = mark < 1.5 ? Hover.rgb : mark < 2.5 ? Selected.rgb : Talk.rgb;
return float4(c, saturate(ring * (seen / hits) * Strength));
"""


def outline():
    m = fresh_material("M_EIOutline")
    # GitHub #341: a translucent unlit surface on AEIOrderMarks' quads over the marked figures, drawn over everything
    # (no depth test, last in sort order), unfogged. Before, a post-process pass over the whole view cost a phone
    # about 30 FPS (the ring's lookups) and then about 2 FPS on its own.
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_SURFACE)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("disable_depth_test", True)
    m.set_editor_property("use_translucency_vertex_fog", False)
    # CL-551: ahead of the temporal upscaler, which resolves the ring with the scene.
    m.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    # The scene textures the HLSL reads, wired in so the material binds them.
    pins = {}
    for i, (name, tid) in enumerate((("Stencil", unreal.SceneTextureId.PPI_CUSTOM_STENCIL),
                                     ("Custom", unreal.SceneTextureId.PPI_CUSTOM_DEPTH), ("Depth", unreal.SceneTextureId.PPI_SCENE_DEPTH))):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionSceneTexture, -900, i * 120)
        node.set_editor_property("scene_texture_id", tid)
        pins[name] = (node, "Color")
    hover = vector_param(m, "Hover", -900, 500)
    hover.set_editor_property("default_value", unreal.LinearColor(1.0, 0.78, 0.35, 1.0))
    selected = vector_param(m, "Selected", -900, 650)
    selected.set_editor_property("default_value", unreal.LinearColor(0.75, 0.9, 1.0, 1.0))
    talk = vector_param(m, "Talk", -900, 1000)
    talk.set_editor_property("default_value", unreal.LinearColor(0.55, 1.0, 0.55, 1.0))
    width = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -900, 800)
    width.set_editor_property("parameter_name", "Width")
    width.set_editor_property("default_value", 2.5)
    strength = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -900, 900)
    strength.set_editor_property("parameter_name", "Strength")
    strength.set_editor_property("default_value", 0.9)
    pins.update({"Hover": (hover, ""), "Selected": (selected, ""), "Talk": (talk, ""), "Width": (width, ""), "Strength": (strength, "")})
    ring = custom_node(m, OUTLINE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, pins, -400, 0, "EI glow outline")
    colour = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -150, 0)
    for channel, on in (("r", True), ("g", True), ("b", True), ("a", False)):
        colour.set_editor_property(channel, on)
    MEL.connect_material_expressions(ring, "", colour, "")
    MEL.connect_material_property(colour, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    alpha = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -150, 150)
    for channel, on in (("r", False), ("g", False), ("b", False), ("a", True)):
        alpha.set_editor_property(channel, on)
    MEL.connect_material_expressions(ring, "", alpha, "")
    MEL.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)
    return m


def outline_material_only():
    m = outline()
    errors = MEL.recompile_material(m)
    if errors:
        unreal.log_error(f"EI_ASSETS M_EIOutline errors {errors}")
    ASSETS.save_loaded_asset(m)
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")


def pt_tonemap():
    m = fresh_material("M_EIPathTraceTonemap")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_REPLACING_TONEMAPPER)
    scene = MEL.create_material_expression(m, unreal.MaterialExpressionSceneTexture, -700, 0)
    scene.set_editor_property("scene_texture_id", unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    # The replacing tonemapper's input 2 is the engine's combined bloom (EPostProcessMaterialInput::CombinedBloom).
    bloom = MEL.create_material_expression(m, unreal.MaterialExpressionSceneTexture, -700, 100)
    bloom.set_editor_property("scene_texture_id", unreal.SceneTextureId.PPI_POST_PROCESS_INPUT2)
    exposure = MEL.create_material_expression(m, unreal.MaterialExpressionEyeAdaptation, -700, 200)
    curve = custom_node(m, PT_TONEMAP_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "In": (scene, "Color"), "B": (bloom, "Color"), "E": (exposure, "")}, -400, 0, "EI AgX")
    MEL.connect_material_property(curve, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


# The remake's foliage sway (figure.gd FOLIAGE_SHADER with weather_wind.gd
# SWAY) as a world position offset in centimetres. The remake's world XZ is
# Unreal's XY in metres and its y (up) Unreal's z. Root: the figure's origin
# (UV1, metres); H: the vertex height above it and the stiffness (UV2);
# S, Ph: the MPC_EIWind frame (UEIWindSubsystem).
SWAY_HLSL = """
float hgt = H.x;
if (hgt <= 0.05 || S.z <= 0.0) return float3(0, 0, 0);
float along = dot(Root, S.xy);
float storm = saturate((S.w - 0.1) / 0.9);
float gust = (0.32 + 0.06 * storm
    + (0.18 + 0.03 * storm) * sin(along * 0.78539816 - Ph.x + Root.x * 0.05 * 0.18)
    + (0.10 + 0.06 * storm) * sin(along * 0.36959914 - Ph.y)) / 0.75;
float drive = S.z * Enable;
float bend = (0.012 * hgt + 0.0006 * hgt * hgt) * gust * drive;
bend *= lerp(1.0, 0.2 * saturate(hgt / 2.5), H.y);
float3 w = P / 100.0;
float flutter = sin(Ph.w + w.x * 1.7 + w.z * 2.3 + w.y * 1.1) * 0.018 * min(hgt, 2.0) * drive * (1.0 - H.y);
return float3(S.x * bend + 0.6 * flutter, S.y * bend - 0.6 * flutter, -0.3 * bend * bend + 0.5 * flutter) * 100.0;
"""


def wind_collection():
    # The global wind frame, the remake's ei_wind_state / ei_wind_phases.
    # Updated in place: the collection cannot be deleted while materials use it.
    if ASSETS.does_asset_exist(WIND):
        c = unreal.load_asset(WIND)
        # Keep existing parameters: new ones get new GUIDs, which breaks every
        # saved material that reads the collection.
        if len(c.get_editor_property("vector_parameters")) == 2:
            return c
    else:
        c = TOOLS.create_asset("MPC_EIWind", FOLDER, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    params = []
    for name, value in (("WindState", unreal.LinearColor(1, 0, 0, 0)), ("WindPhases", unreal.LinearColor(0, 0, 0, 0))):
        v = unreal.CollectionVectorParameter()
        v.set_editor_property("parameter_name", name)
        v.set_editor_property("default_value", value)
        params.append(v)
    c.set_editor_property("vector_parameters", params)
    return c


def weather_collection():
    # gfx_weather_surfaces / gfx_rain_puddles: the zone's surface wetness
    # (surface_weather.gd, 18 s to wet, 80 s to dry) and the rain (0..1).
    if ASSETS.does_asset_exist(WEATHER):
        c = unreal.load_asset(WEATHER)
        if len(c.get_editor_property("scalar_parameters")) == 2:  # keep the GUIDs (wind_collection)
            return c
    else:
        c = TOOLS.create_asset("MPC_EIWeather", FOLDER, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    params = []
    for name in ("Wetness", "Rain"):
        v = unreal.CollectionScalarParameter()
        v.set_editor_property("parameter_name", name)
        v.set_editor_property("default_value", 0.0)
        params.append(v)
    c.set_editor_property("scalar_parameters", params)
    return c


def arena_collection():
    # Figures share daylight and character light. Foliage also uses the wind collection.
    names = ("Fill", "ToSun", "SunLight", "AmbientLight", "HeroColour", *CLASSIC_HERO_POSITIONS)
    params = []
    if ASSETS.does_asset_exist(ARENA_COLLECTION):
        c = unreal.load_asset(ARENA_COLLECTION)
        params = list(c.get_editor_property("vector_parameters"))
    else:
        c = TOOLS.create_asset("MPC_EIArena", FOLDER, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    existing = {str(p.get_editor_property("parameter_name")) for p in params}
    missing = [name for name in names if name not in existing]
    scalars = list(c.get_editor_property("scalar_parameters"))
    # Scalars with their defaults: ObjectsLightingCoeff is the figure lighting coefficient (GitHub #293, Q-95).
    wanted_scalars = (("ReconstructedFigureNormals", 0.0), ("ObjectsLightingCoeff", OBJECTS_LIGHTING_COEFF))
    have_scalars = {str(p.get_editor_property("parameter_name")) for p in scalars}
    missing_scalars = [(n, v) for n, v in wanted_scalars if n not in have_scalars]
    if not missing and not missing_scalars:
        return c
    # Keep the GUIDs of the daylight parameters referenced by existing materials.
    for name in missing:
        v = unreal.CollectionVectorParameter()
        v.set_editor_property("parameter_name", name)
        v.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
        params.append(v)
    if missing:
        c.set_editor_property("vector_parameters", params)
    if missing_scalars:
        for scalar_name, default in missing_scalars:
            sp = unreal.CollectionScalarParameter()
            sp.set_editor_property("parameter_name", scalar_name)
            sp.set_editor_property("default_value", default)
            scalars.append(sp)
        c.set_editor_property("scalar_parameters", scalars)
    ASSETS.save_loaded_asset(c)
    return c


def vector_param(m, name, x, y):
    node = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    return node


def collection_param(m, collection, name, x, y):
    node = MEL.create_material_expression(m, unreal.MaterialExpressionCollectionParameter, x, y)
    node.set_editor_property("collection", collection)
    node.set_editor_property("parameter_name", name)
    return node


def custom_node(m, code, out_type, inputs, x, y, desc, extra=()):
    node = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property("code", code)
    node.set_editor_property("output_type", out_type)
    node.set_editor_property("description", desc)
    pins = []
    for k in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", k)
        pins.append(pin)
    node.set_editor_property("inputs", pins)
    outs = []
    for name in extra:  # a name (float) or (name, output type)
        name, kind = name if isinstance(name, tuple) else (name, unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        o = unreal.CustomOutput()
        o.set_editor_property("output_name", name)
        o.set_editor_property("output_type", kind)
        outs.append(o)
    if outs:
        node.set_editor_property("additional_outputs", outs)
    for k, (src, pin) in inputs.items():
        MEL.connect_material_expressions(src, pin, node, k)
    return node


def noise_texture(m, name, x, y):
    # Filled at load with ei::gfx::noiseNormalMap (normal RGB, height A).
    node = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("texture", unreal.load_asset("/Engine/EngineMaterials/DefaultNormal"))
    node.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    return node


def sway(m, collection):
    def wind(name, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionCollectionParameter, -900, y)
        node.set_editor_property("collection", collection)
        node.set_editor_property("parameter_name", name)
        return node

    def uv(index, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -900, y)
        node.set_editor_property("coordinate_index", index)
        return node

    enable = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -900, 1100)
    enable.set_editor_property("parameter_name", "Wind")
    enable.set_editor_property("default_value", 1.0)
    inputs = {"P": MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -900, 500),
              "Root": uv(1, 600), "H": uv(2, 700), "S": wind("WindState", 800), "Ph": wind("WindPhases", 900),
              "Enable": enable}
    custom = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, -500, 700)
    custom.set_editor_property("code", SWAY_HLSL)
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("description", "EI foliage sway")
    pins = []
    for k in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", k)
        pins.append(pin)
    custom.set_editor_property("inputs", pins)
    for k, node in inputs.items():
        MEL.connect_material_expressions(node, "", custom, k)
    MEL.connect_material_property(custom, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)


# gfx_sharp_units (unit_model.gd SHARP_FETCH; units only, Sharp = 1): the
# texture at mip bias -0.5, and up close (the screen covers more than one texel
# per pixel: k = clamp(-log2(max |dp/dx|^2, |dp/dy|^2), 0, 1)) mixed by k with a
# five-tap Catmull-Rom (bicubic) read clamped to the four nearest texels, so
# faces and armour stay crisp without ringing; alpha stays the plain fetch.
FIGURE_FETCH_HLSL = """
#if RAYHITGROUPSHADER || COMPUTESHADER
// Ray hit groups have no screen derivatives: the plain level-0 texel.
return Tex.SampleLevel(TexSampler, UV, 0);
#else
float4 lin = Tex.SampleBias(TexSampler, UV, Sharp > 0.5 ? -0.5 : 0.0);
if (Sharp < 0.5) {
	return lin;
}
uint tw, th;
Tex.GetDimensions(tw, th);
float2 size = float2(tw, th);
float2 p = UV * size;
float2 dx = ddx(p), dy = ddy(p);
float k = saturate(-log2(max(dot(dx, dx), dot(dy, dy))));
if (k <= 0.0) {
	return lin;
}
float2 tc = floor(p - 0.5) + 0.5;
float2 f = p - tc;
float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
float2 w3 = f * f * (-0.5 + 0.5 * f);
float2 w12 = w1 + w2;
float2 t0 = (tc - 1.0) / size, t3 = (tc + 2.0) / size, t12 = (tc + w2 / w12) / size;
float3 c = Tex.SampleLevel(TexSampler, float2(t12.x, t0.y), 0).rgb * (w12.x * w0.y)
	+ Tex.SampleLevel(TexSampler, float2(t0.x, t12.y), 0).rgb * (w0.x * w12.y)
	+ Tex.SampleLevel(TexSampler, t12, 0).rgb * (w12.x * w12.y)
	+ Tex.SampleLevel(TexSampler, float2(t3.x, t12.y), 0).rgb * (w3.x * w12.y)
	+ Tex.SampleLevel(TexSampler, float2(t12.x, t3.y), 0).rgb * (w12.x * w3.y);
c /= w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
int2 isz = int2(tw, th);
int2 i0 = int2(floor(tc));
int2 i1 = ((i0 + 1) % isz + isz) % isz;
i0 = (i0 % isz + isz) % isz;
float3 a = Tex.Load(int3(i0, 0)).rgb, b = Tex.Load(int3(i1.x, i0.y, 0)).rgb;
float3 d = Tex.Load(int3(i0.x, i1.y, 0)).rgb, e = Tex.Load(int3(i1, 0)).rgb;
c = clamp(c, min(min(a, b), min(d, e)), max(max(a, b), max(d, e)));
return float4(lerp(lin.rgb, c, k), lin.a);
#endif
"""


# gfx_ground_contact (ground_contact_shader.gd contact_locate): where a placed
# part's face (UV3: its band, BASE flag) is within 2.5 bands of the ground
# under it (GroundHeights, bilinear over the grid), the strength 0.7 fades
# from 30 to 45 m, BASE parts keep their upward faces, eases in from a band
# under the ground and out at the water line (GroundCells R); a wall samples
# the ground folded out by its rise along its horizontal normal. Returns the
# ground point (Unreal cm) for the runtime virtual texture; S, Rise.
CONTACT_LOCATE_HLSL = """
S = 0.0;
Rise = 0.0;
float3 n = normalize(N);
float band = C.x;
float3 local = P - Origin.xyz;
float2 e = float2(local.x, -local.y) / 100.0;
float s = On * 0.7 * (1.0 - smoothstep(30.0, 45.0, Dist / 100.0));
if (C.y > 0.5) {
	s *= 1.0 - smoothstep(0.5, 0.8, n.z);
}
if (s <= 0.0 || band <= 0.0 || Size.x < 2.0 || e.x < 0.0 || e.y < 0.0 || e.x >= Size.x - 1.0 || e.y >= Size.y - 1.0) {
	return P;
}
int2 c = int2(floor(e));
float2 f = e - float2(c);
float h = lerp(lerp(Heights.Load(int3(c, 0)).r, Heights.Load(int3(c + int2(1, 0), 0)).r, f.x),
	lerp(Heights.Load(int3(c + int2(0, 1), 0)).r, Heights.Load(int3(c + int2(1, 1), 0)).r, f.x), f.y);
float clearance = local.z / 100.0 - h;
s *= smoothstep(-max(band, 0.02), 0.0, clearance);
float rise = max(clearance, 0.0);
if (s <= 0.0 || rise > band * 2.5) {
	return P;
}
int2 ci = clamp(c, int2(0, 0), int2(Size.xy) - 2);  // the cells are one fewer than the grid vertices
float2 cell = Cells.Load(int3(ci, 0)).rg;
float horizontal = length(n.xy);
// ROAD (tiledesc.reg type 7) has an authored paving pattern. Keep it on the ground
// where a wall meets it, including when the outward-folded sample crosses onto the road.
bool wall = horizontal >= 0.7;
if (wall && cell.g == 7.0) return P;
s *= smoothstep(0.025, 0.10, h - cell.r);
if (s <= 0.0) {
	return P;
}
float2 fe = e;
if (horizontal > 1e-3 && rise > 0.001) {
	fe += float2(n.x, -n.y) / horizontal * smoothstep(0.2, 0.7, horizontal) * rise;
}
if (fe.x >= 0.0 && fe.y >= 0.0 && fe.x < Size.x - 1.0 && fe.y < Size.y - 1.0) {
	int2 c2 = int2(floor(fe));
	if (wall && Cells.Load(int3(c2, 0)).g == 7.0) return P;
	float2 f2 = fe - float2(c2);
	h = lerp(lerp(Heights.Load(int3(c2, 0)).r, Heights.Load(int3(c2 + int2(1, 0), 0)).r, f2.x),
		lerp(Heights.Load(int3(c2 + int2(0, 1), 0)).r, Heights.Load(int3(c2 + int2(1, 1), 0)).r, f2.x), f2.y);
} else {
	fe = e;
}
S = s;
Rise = rise;
return float3(fe.x * 100.0, -fe.y * 100.0, h * 100.0) + Origin.xyz;
"""
# contact_weight / contact_noise and the band's blend: the ground's colour,
# normal and surface (the runtime virtual texture at the folded point) over
# the figure's by the noisy weight x strength, and the contact shade.
CONTACT_BLEND_HLSL = """
struct EIContact {
	uint H(uint x) { x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu; x ^= x >> 16u; return x; }
	float L(int2 p) { return float(H(uint(p.x) * 73856093u ^ uint(p.y) * 19349663u) & 65535u) / 65535.0; }
	float N1(float2 p) {
		int2 i = int2(floor(p));
		float2 f = frac(p);
		f = f * f * (3.0 - 2.0 * f);
		return lerp(lerp(L(i), L(i + int2(1, 0)), f.x), lerp(L(i + int2(0, 1)), L(i + int2(1, 1)), f.x), f.y);
	}
	float N(float2 p) {
		float2 w = float2(N1(p * 0.7 + float2(3.1, -1.7)), N1(p * 0.7 + float2(-7.7, 5.3))) - 0.5;
		p += w * 0.7;
		return saturate((N1(p * 1.25) * 0.55 + N1(p * 3.7 + 17.3) * 0.3 + N1(p * 9.1 - 5.9) * 0.15 - 0.5) * 1.8 + 0.5);
	}
};
Nrm = normalize(FN);
R = Rough;
Sp = Spec;
if (S <= 0.0) {
	return Col;
}
EIContact k;
float band = C.x;
float up = normalize(WN).z;
float noise = k.N(float2(G.x - Origin.x, -(G.y - Origin.y)) / 100.0);
float grass = saturate((MC.g - max(MC.r, MC.b)) * 8.0 / max(MC.g, 0.05));
float detail = dot(GC - MC, float3(0.2126, 0.7152, 0.0722));
float facing = lerp(0.75, 1.25, saturate(up)) * (1.0 - 0.4 * saturate(-up));
float material = lerp(0.85, 1.2 + 1.2 * clamp(detail, -0.25, 0.25), grass);
float reach = band * facing * (0.5 + 0.8 * noise) * material;
float edge = min(reach, max(reach * 0.25, 0.015));
float w = (1.0 - smoothstep(reach - edge, reach, Rise)) * S;
float dark = lerp(1.0, 1.0 - 0.2 * (1.0 - smoothstep(0.0, 0.15, Rise)) - 0.1 * (1.0 - smoothstep(0.0, band * 0.6, Rise)), S);
Nrm = normalize(lerp(normalize(FN), normalize(GN), w));
R = lerp(Rough, GR, w);
Sp = lerp(Spec, GS, w);
// -EIGroundContactDebug: 1 the weight in red, 2 the sampled ground colour.
if (Debug > 1.5) {
	return GC;
}
if (Debug > 0.5) {
	return lerp(Col, float3(1.0, 0.0, 0.0), w);
}
return lerp(Col, GC, w) * dark;
"""
GROUND_RVT = None


def ground_rvt():
    # The ground's runtime virtual texture (base colour, world normal,
    # roughness, specular), 256 x 256-texel tiles over the map's unit box.
    path = FOLDER + "/RVT_EIGround"
    rvt = unreal.load_asset(path) if ASSETS.does_asset_exist(path) else None
    if rvt is None:
        rvt = unreal.AssetToolsHelpers.get_asset_tools().create_asset("RVT_EIGround", FOLDER, unreal.RuntimeVirtualTexture, unreal.RuntimeVirtualTextureFactory())
    rvt.set_editor_property("material_type", unreal.RuntimeVirtualTextureMaterialType.BASE_COLOR_NORMAL_SPECULAR)
    ASSETS.save_loaded_asset(rvt)
    return rvt


def ground_contact(m, col, fn, rough, spec):
    # Wraps the figure's colour, world normal, roughness and specular in the
    # contact band; returns the four outputs (node, pin).
    def param(cls, name, y, value=None):
        node = MEL.create_material_expression(m, cls, -2200, y)
        node.set_editor_property("parameter_name", name)
        if value is not None:
            node.set_editor_property("default_value", value)
        return node

    on = param(unreal.MaterialExpressionScalarParameter, "Contact", 1400, 0.0)
    heights = param(unreal.MaterialExpressionTextureObjectParameter, "GroundHeights", 1500)
    heights.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    cells = param(unreal.MaterialExpressionTextureObjectParameter, "GroundCells", 1600)
    cells.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    size = param(unreal.MaterialExpressionVectorParameter, "GroundSize", 1700, unreal.LinearColor(0, 0, 0, 0))
    terrain_origin = param(unreal.MaterialExpressionVectorParameter, "TerrainOrigin", 1750, unreal.LinearColor(0, 0, 0, 0))
    uv3 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -2200, 1800)
    uv3.set_editor_property("coordinate_index", 3)
    wn = MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -2200, 1900)
    locate = custom_node(m, CONTACT_LOCATE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -2200, 2000), ""),
        "Origin": (terrain_origin, ""), "N": (wn, ""), "C": (uv3, ""), "On": (on, ""), "Heights": (heights, ""), "Cells": (cells, ""), "Size": (size, ""),
        "Dist": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -2200, 2100), "")},
        -1900, 1600, "EI contact locate", ("S", "Rise"))
    samples = []
    for i, bias in enumerate((None, 2.0)):
        rvt = MEL.create_material_expression(m, unreal.MaterialExpressionRuntimeVirtualTextureSample, -1600, 1500 + i * 300)
        rvt.set_editor_property("virtual_texture", GROUND_RVT)
        rvt.set_editor_property("material_type", unreal.RuntimeVirtualTextureMaterialType.BASE_COLOR_NORMAL_SPECULAR)
        if bias is not None:
            # The broad colour (the remake's 4 x footprint): two mips coarser.
            rvt.set_editor_property("mip_value_mode", unreal.RuntimeVirtualTextureMipValueMode.RVTMVM_MIP_BIAS)
            MEL.connect_material_expressions(constant(m, bias, -1800, 1900), "", rvt, "MipValue")
        MEL.connect_material_expressions(locate, "", rvt, "WorldPosition")
        samples.append(rvt)
    blend = custom_node(m, CONTACT_BLEND_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Origin": (terrain_origin, ""), "Col": col, "FN": fn, "Rough": rough, "Spec": spec, "WN": (wn, ""), "C": (uv3, ""),
        "S": (locate, "S"), "Rise": (locate, "Rise"), "G": (locate, ""),
        "GC": (samples[0], "BaseColor"), "GN": (samples[0], "Normal"), "GR": (samples[0], "Roughness"),
        "GS": (samples[0], "Specular"), "MC": (samples[1], "BaseColor"),
        "Debug": (param(unreal.MaterialExpressionScalarParameter, "ContactDebug", 2200, 0.0), "")},
        -1300, 1500, "EI ground contact", (("Nrm", unreal.CustomMaterialOutputType.CMOT_FLOAT3), "R", "Sp"))
    return (blend, ""), (blend, "Nrm"), (blend, "R"), (blend, "Sp")


# gfx_materials for units: Surface (linear, mipped) holds the layers'
# highlight, roughness and metalness; specular 0.1 + 0.4 x highlight as for
# the atlas families. Without it the material's scalar parameters.
FIGURE_SURFACE_HLSL = """
Spec = Traced > 0.0 ? Traced : S;
Metal = M;
if (On < 0.5) {
	return R;
}
float3 s = Texture2DSample(Surface, SurfaceSampler, UV).rgb;
Spec = 0.1 + 0.4 * s.r;
if (Traced > 0.0) {
	Spec = Traced;
}
Metal = s.b;
return s.g;
"""


# World props share the unused Surface sampler of a non-layered figure. Detail is
# (strength, authored map, width, height). Zero leaves the entire unit response intact.
FIGURE_RELIEF_HLSL = """
Rough = R;
Metal = M;
LightingNormal = Base;
[branch] if (Detail.x <= 0.0) return N;
bool painted = Detail.y > 0.5;
float distanceM = length(P - Eye) * 0.01;
float fade = 1.0 - (painted ? smoothstep(24.0, 60.0, distanceM) : smoothstep(14.0, 40.0, distanceM));
#if PIXELSHADER
float2 coords = UV * Detail.zw;
float footprint = max(length(ddx(coords)), length(ddy(coords)));
fade *= 1.0 - (painted ? smoothstep(2.0, 8.0, footprint) : smoothstep(1.2, 4.0, footprint));
#endif
float4 data = Texture2DSample(Surface, SurfaceSampler, UV);
if (painted) {
	Rough = lerp(max(data.b, 0.65), data.b, fade);
	Metal = data.a;
}
if (fade <= 0.0) return N;
// Packed linear XY for the authored atlas, or the bounded slope of the original
// colour texture at 1/1024 precision. Both are in mesh UV order (V=0 at row 0).
float2 xy = (painted ? data.rg * 2.0 - 1.0 : (data.rg * 255.0 - 128.0) / 1024.0) * (Detail.x * fade);
float3 n = normalize(N);
float3 t = AlongU - n * dot(n, AlongU);
float length2 = dot(t, t);
if (length2 < 1.e-10) return N;
t *= rsqrt(length2);
float3 b = cross(n, t);
b *= dot(b, AlongV) < 0.0 ? -1.0 : 1.0;
float3 delta = xy.x * t + xy.y * b + (sqrt(saturate(1.0 - dot(xy,xy))) - 1.0) * n;
// Preserve the chosen side at grazing angles. The tracer applies the winding
// sign to its reconstructed normal after evaluating this graph.
float facing = dot(n, V);
float change = dot(delta, V) * (facing < 0.0 ? -1.0 : 1.0);
if (change < 0.0) delta *= min(1.0, 0.8 * abs(facing) / -change);
LightingNormal = normalize(Base + delta);
return normalize(n + delta);
"""


def figure_relief(m, surface_tex, response, normal, surface_normal):
    def axis(value, y):
        c = MEL.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -1600, y)
        c.set_editor_property("constant", unreal.LinearColor(*value, 0.0))
        world = MEL.create_material_expression(m, unreal.MaterialExpressionTransform, -1400, y)
        world.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
        world.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        MEL.connect_material_expressions(c, "", world, "")
        return (world, "")

    return custom_node(m, FIGURE_RELIEF_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "N": surface_normal, "Base": normal, "R": (response, ""), "M": (response, "Metal"),
        "Surface": (surface_tex, ""), "Detail": (vector_param(m, "ObjectDetail", -1100, 2800), "RGBA"),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1100, 2900), ""),
        "AlongU": axis((1, 0, 0), 3000), "AlongV": axis((0, 1, 0), 3100),
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1100, 3200), ""),
        "Eye": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -1100, 3300), ""),
        "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -1100, 3400), "")},
        0, 2800, "EI figure surface detail", ("Rough", "Metal", ("LightingNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3)))


# Wound marks (unit_wounds.gd, unit_model.gd WOUND_FETCH ei_unit_wound): the
# figure's composed ARGB4444 wound layer (linear UNORM, its own mips) over the
# skin, source-over in encoded colour with the same UVs; the alpha is the
# combined coverage. WoundOn 0 (unwounded) leaves the fetch untouched.
FIGURE_WOUND_HLSL = """
if (On < 0.5) {
	return Base;
}
#if RAYHITGROUPSHADER || COMPUTESHADER
float4 w = Wound.SampleLevel(WoundSampler, UV, 0);
#else
float4 w = Wound.Sample(WoundSampler, UV);
#endif
float3 b = max(Base.rgb, 0.0);
float3 enc = select(b <= 0.0031308, b * 12.92, 1.055 * pow(b, 1.0 / 2.4) - 0.055);
float a = w.a + Base.a * (1.0 - w.a);
float3 rgb = (w.rgb * w.a + enc * Base.a * (1.0 - w.a)) / max(a, 1e-8);
float3 lin = select(rgb <= 0.04045, rgb / 12.92, pow(max((rgb + 0.055) / 1.055, 0.0), 2.4));
return float4(lin, a);
"""


# Invisibility (unit_model.gd set_invisible, the unit shader's screen door):
# with Stealth > 0 the pixels whose 4 x 4 Bayer threshold (b + 0.5) / 16 lies
# under it are dropped (0.5: every other one), in the shadow passes as well.
# AlphaTest keeps an alpha-tested texture's own 0.5 test. Ray traced hits keep
# the figure whole (no screen position there).
FIGURE_STEALTH_HLSL = """
float keep = AlphaTest > 0.5 ? step(0.5, Alpha) : 1.0;
#if !(RAYHITGROUPSHADER || COMPUTESHADER)
if (Stealth > 0.0) {
	const float b[16] = {0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0};
	uint2 p = uint2(Parameters.SvPosition.xy) % 4;
	if ((b[p.x + p.y * 4] + 0.5) / 16.0 < Stealth) {
		keep = 0.0;
	}
}
#endif
return keep;
"""


# CameraFade's DITHER_FRAG (ui/camera_fade.gd): the fragment's object number in
# the vertex colour (ei::camerafade::objectColor), its fade in a small texture
# and a screen door. The remake's fixed 4 x 4 pattern survives upscaling as a visible
# lattice; this noise moves every frame, so the temporal upscaler resolves it to a
# smooth transparency. The shadow pass keeps the whole figure.
FIGURE_FADE_HLSL = """
float keep = Alpha;
#if !(RAYHITGROUPSHADER || COMPUTESHADER)
uint id = uint(Id.r * 255.0 + 0.5) + 256u * uint(Id.g * 255.0 + 0.5);
float fade = ObjectFade.Load(int3(int(id & 255u), int(id >> 8), 0)).r;
if (fade > 0.0) {
	float2 p = Parameters.SvPosition.xy + 5.588238 * float(View.StateFrameIndexMod8);
	// The moving noise resolves to a smooth veil of what it keeps, where the remake's fixed
	// pattern stays a dark lattice: at 35 % thin leaves and branches left nothing to see, so
	// cut-out texels keep more. A solid wall drops what camera_fade.gd drops, or the party stays hidden.
	if (frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))) < fade * (Thin > 0.5 ? 0.45 : 1.0)) {
		keep = 0.0;
	}
}
#endif
return keep;
"""


# EIWispGlow (wisp_glow.gd) on unit_model.gd's soft-alpha figure: the wisp's atlas is translucent throughout (its
# alpha tops out at 119/255), so the 0.5 alpha test of the masked figure discarded every texel (CL-198). The authored
# crystal facets shine: a face normal from the position's derivatives, a pulse with a phase of its own per object
# (wisp_phase from the unit), the albedo dimmed to a quarter and the alpha raised (x 2.1, at most 0.88).
WISP_GLOW_HLSL = """
float3 face = normalize(cross(ddx(P), ddy(P)));
float facet = 0.55 + 0.45 * abs(dot(face, normalize(V)));
float phase = 6.2831853 * frac(dot(O, float3(0.0061803, 0.0038197, 0.0)));
float pulse = 0.5 + 0.5 * sin(T * 2.2 + phase);
float brightest = max(C.r, max(C.g, C.b));
float3 crystal = lerp(C, brightest.xxx, 0.12);
return C * 0.25 + crystal * facet * (1.0 + 1.1 * pulse);
"""


def figure_wisp(name="M_EIFigureWisp"):
    m = fresh_material(name)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    tex_object = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1000, 0)
    tex_object.set_editor_property("parameter_name", "Tex")
    tex_object.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
    sharp = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, 150)
    sharp.set_editor_property("parameter_name", "Sharp")
    sharp.set_editor_property("default_value", 0.0)
    fetch = custom_node(m, FIGURE_FETCH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
        "Tex": (tex_object, ""), "Sharp": (sharp, ""),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1000, 250), "")}, -800, 0, "EI figure fetch")
    rgb_mask = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -650, 0)
    for channel, on in (("r", True), ("g", True), ("b", True), ("a", False)):
        rgb_mask.set_editor_property(channel, on)
    MEL.connect_material_expressions(fetch, "", rgb_mask, "")
    alpha_mask = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -650, 100)
    for channel, on in (("r", False), ("g", False), ("b", False), ("a", True)):
        alpha_mask.set_editor_property(channel, on)
    MEL.connect_material_expressions(fetch, "", alpha_mask, "")
    tint = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -600, 250)
    tint.set_editor_property("parameter_name", "Tint")
    tint.set_editor_property("default_value", unreal.LinearColor(1, 1, 1, 1))
    mul = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -450, 0)
    MEL.connect_material_expressions(rgb_mask, "", mul, "A")
    MEL.connect_material_expressions(tint, "RGB", mul, "B")
    glow = custom_node(m, WISP_GLOW_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "C": (mul, ""),
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -650, 300), ""),
        "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -650, 400), ""),
        "O": (MEL.create_material_expression(m, unreal.MaterialExpressionObjectPositionWS, -650, 500), ""),
        "T": (MEL.create_material_expression(m, unreal.MaterialExpressionTime, -650, 600), "")}, -250, 0, "EI wisp glow")
    MEL.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    raised = custom_node(m, "return min(A * 2.1, 0.88);", unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "A": (alpha_mask, "")}, -250, 200, "EI wisp alpha")
    MEL.connect_material_property(raised, "", unreal.MaterialProperty.MP_OPACITY)
    return m


def figure_wounds(m, fetch):
    # GH-352. Both the field and the HUD sample the unit's wound layer before tint and masking.
    wound_tex = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1000, -300)
    wound_tex.set_editor_property("parameter_name", "Wound")
    wound_tex.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    wound_on = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, -200)
    wound_on.set_editor_property("parameter_name", "WoundOn")
    wound_on.set_editor_property("default_value", 0.0)
    return custom_node(m, FIGURE_WOUND_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
        "Base": (fetch, ""), "Wound": (wound_tex, ""), "On": (wound_on, ""),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1000, -100), "")}, -700, -150, "EI unit wounds")


def figure_unlit(name="M_EIFigureUnlit", one_sided=False):
    # The HUD's figures (party faces, weapon bar, belt; EIPortraits): the
    # figure texture unshaded, as the original's interface draws them. Unlit,
    # so a scene capture rendered with the main renderer (which draws no
    # lighting) sees the colour, and its alpha the coverage. Masked at 0.5,
    # two-sided; the same Tex, Sharp and Tint as M_EIFigure. one_sided: the
    # item view's M_EIFigureItemUnlit, front faces only as the original draws
    # (D3D cull mode 2): an inventory figure's inner shell is painted black on
    # its layer (the hadagan plate's shoulder pads, GitHub #139).
    m = fresh_material(name)
    m.set_editor_property("two_sided", not one_sided)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    m.set_editor_property("opacity_mask_clip_value", 0.5)
    tex_object = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1000, 0)
    tex_object.set_editor_property("parameter_name", "Tex")
    tex_object.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
    sharp = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, 150)
    sharp.set_editor_property("parameter_name", "Sharp")
    sharp.set_editor_property("default_value", 0.0)
    fetch = custom_node(m, FIGURE_FETCH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
        "Tex": (tex_object, ""), "Sharp": (sharp, ""),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1000, 250), "")}, -800, 0, "EI figure fetch")
    fetch = figure_wounds(m, fetch)
    rgb_mask = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -650, 0)
    for channel, on in (("r", True), ("g", True), ("b", True), ("a", False)):
        rgb_mask.set_editor_property(channel, on)
    MEL.connect_material_expressions(fetch, "", rgb_mask, "")
    alpha_mask = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -650, 100)
    for channel, on in (("r", False), ("g", False), ("b", False), ("a", True)):
        alpha_mask.set_editor_property(channel, on)
    MEL.connect_material_expressions(fetch, "", alpha_mask, "")
    tint = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -600, 250)
    tint.set_editor_property("parameter_name", "Tint")
    tint.set_editor_property("default_value", unreal.LinearColor(1, 1, 1, 1))
    mul = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -300, 0)
    MEL.connect_material_expressions(rgb_mask, "", mul, "A")
    MEL.connect_material_expressions(tint, "RGB", mul, "B")
    MEL.connect_material_property(mul, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(alpha_mask, "", unreal.MaterialProperty.MP_OPACITY_MASK)
    return m


# A card's normal. Godot's cull_disabled turns it by the winding, so a card that stores its normal on the back of the
# face stays turned from a sun above: the deep dark leaves of its canopies, with the few cards that face it lit. Under
# the raster light (Fill.a above 0) so here. Under a summed light or a tracer the card turns to the viewed side, where
# such a card faced canopies seen from above to the ground.
FIGURE_CARD_FACING_HLSL = """
float3 n = normalize(N);
// A leaf texel's card stores its normal on the other side from the bark's closed surface, as seen from the winding here:
// lime sunward cards at noon with the bark's sign, dark bark (trunk 27 24 16 against 41 33 24) with the leaves' for both.
if (Fill.a > 0.0) {
	float s = Leaf > 0.5 ? -1.0 : 1.0;
	return n * (Sign < 0.0 ? -s : s);
}
return dot(n, V) < 0.0 ? -n : n;
"""


# The original's figure lighting coefficient (registry ObjectsLightingCoeff): FigureMeshDrawer::DrawLit 0x5a7a70 gives
# every light on a unit or map-object figure (the sun and the point lights, not the ambient or the emission) the
# product coeff x material diffuse x light colour before 3dfpfpu's max and clamp. The original CD 1.06 installer
# wrote 2.0 (CL-258, GitHub #285, owner decision Q-17); game.exe's own default, 1.0, is the GOG release's. The land
# never reads it, and grass keeps 1. The figures read it from MPC_EIArena ObjectsLightingCoeff (default this value), so
# the figure_lighting option can choose 1.0 at run time (GitHub #293, owner Q-95).
OBJECTS_LIGHTING_COEFF = 2.0

# ei::gfx::arenaLight on a figure: Godot's light_code shows lin(max(ambient, sun x n.l)), unoccluded, while the engine
# sums its sky, its sun and the fill. The albedo takes the ratio, the emission the fill. Campaign worlds: Fill 0.
# EI_OBJECTS_COEFF: the collection's ObjectsLightingCoeff on figures (input Coeff), 1 on grass (figure_response, grass_response).
ARENA_FIGURE_RESPONSE_HLSL = """
Glow = float3(0, 0, 0);
if (Fill.a <= 0.0) {
	return Col;
}
#define EI_LIN(v) select(v <= 0.04045, v / 12.92, pow((v + 0.055) / 1.055, 2.4))
float x = saturate(dot(normalize(N), ToSun.xyz));
float3 dx = min(max(Amb.rgb, EI_OBJECTS_COEFF * SunC.rgb * x), 1.0), d0 = min(max(Amb.rgb, SunC.rgb * ToSun.w), 1.0), dk = d0 * Amb.a, da = Amb.rgb;
float3 gx = EI_LIN(dx), g0 = EI_LIN(d0), sky = EI_LIN(dk), ga = EI_LIN(da);
float3 engine = sky + (g0 - sky) / ToSun.w * x;
float3 lit = Col * gx / max(engine + max(ga - sky, 0.0), 0.001);
// The base colour stops at 1; what a cap facing the sun asks for beyond it goes out as emission (Fill.a: radiance of full light).
Glow = lit * Fill.rgb + max(lit - 1.0, 0.0) * engine * Fill.a;
return lit;
"""

# The original's figure T&L (3dfpfpu.dll 0x1000d910) multiplies the signed
# normal dot product by 1 - d²/r² at each vertex, then takes the RGB maximum.
# Interpolate that contribution across each triangle as the original does.
CLASSIC_HERO_FIGURE_HLSL = """
if (HeroColour.a <= 0.0) return 0.0;
const float4 Lights[] = { HERO_LIGHT_POSITIONS };
float strongest = 0.0;
[unroll]
for (int i = 0; i < HERO_LIGHT_COUNT; ++i) {
    const float4 light = Lights[i];
    if (light.w <= 0.0) continue;
    const float3 delta = light.xyz - Position;
    const float distanceSquared = dot(delta, delta);
    const float inside = saturate(1.0 - distanceSquared / (light.w * light.w));
    const float facing = dot(Normal, delta) * rsqrt(max(distanceSquared, 0.0001));
    strongest = max(strongest, inside * facing);
}
const float3 day = min(max(Ambient.rgb, EI_OBJECTS_COEFF * Sun.rgb * saturate(dot(Normal, ToSun.xyz))), 1.0);
const float3 lit = min(max(day, EI_OBJECTS_COEFF * HeroColour.rgb * strongest), 1.0);
#define EI_HERO_LINEAR(v) select(v <= 0.04045, v / 12.92, pow((v + 0.055) / 1.055, 2.4))
return (EI_HERO_LINEAR(lit) - EI_HERO_LINEAR(day)) * HeroColour.a;
#undef EI_HERO_LINEAR
""".replace("HERO_LIGHT_POSITIONS", ", ".join(CLASSIC_HERO_POSITIONS)).replace(
    "HERO_LIGHT_COUNT", str(len(CLASSIC_HERO_POSITIONS))).replace("EI_OBJECTS_COEFF", "Coeff")


def classic_hero_figure(material, colour, arena_set):
    inputs = {
        "Position": (MEL.create_material_expression(material, unreal.MaterialExpressionWorldPosition, -1000, 1700), ""),
        "Normal": (MEL.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, -1000, 1800), ""),
        "HeroColour": (collection_param(material, arena_set, "HeroColour", -1000, 1900), ""),
        "ToSun": (collection_param(material, arena_set, "ToSun", -1000, 2000), ""),
        "Sun": (collection_param(material, arena_set, "SunLight", -1000, 2100), ""),
        "Ambient": (collection_param(material, arena_set, "AmbientLight", -1000, 2200), ""),
        "Coeff": (collection_param(material, arena_set, "ObjectsLightingCoeff", -1000, 1600), ""),
    }
    for index, name in enumerate(CLASSIC_HERO_POSITIONS):
        inputs[name] = (collection_param(material, arena_set, name, -1000, 2300 + index * 100), "")
    vertex_light = custom_node(material, CLASSIC_HERO_FIGURE_HLSL,
                               unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                               inputs, -650, 1800, "Original character light at figure vertices")
    interpolator = MEL.create_material_expression(material, unreal.MaterialExpressionVertexInterpolator, -400, 1800)
    MEL.connect_material_expressions(vertex_light, "", interpolator, "")
    desktop = mobile_constant(material, interpolator, "", (0.0, 0.0, 0.0), -200, 1800)
    product = MEL.create_material_expression(material, unreal.MaterialExpressionMultiply, 0, 1800)
    MEL.connect_material_expressions(desktop, "", product, "A")
    MEL.connect_material_expressions(colour, "", product, "B")
    return product


# Flora under real-time path tracing, as path_trace.hlsl: the closest hit turns the stored normal to the side of the
# viewed face, not to the view. A card's stored normals are far from its face, |n.g| under 0.5 for a third of the leaf
# area in zone1, so the two differ: crown 34 40 28 by the view, 29 32 20 by the face, 23 28 17 in Godot; in zone12 98 99 102,
# 111 114 118, 133 135 139. A ray's hit has no derivatives. See ei::fig::TracedZeroNormal as well.
FIGURE_STILL_CARD_FACING_HLSL = """
float3 n = normalize(N);
float3 dx = ddx(P);
float3 dy = ddy(P);
float3 g = cross(dx, dy);
if (dot(g, g) <= 0.0) {
	return dot(n, V) < 0.0 ? -n : n;
}
g = normalize(g);
if (dot(g, V) < 0.0) {
	g = -g;
}
if (dot(n, g) < 0.0) {
	n = -n;
}
return normalize(n + V * max(0.05 - dot(n, V), 0.0));
"""


# ei::gfx::TracedLeafShare: what a lit leaf passes under real-time path tracing.
TRACED_LEAF_SHARE = 0.2
# ei::gfx::TracedLeafSun: the part of a leaf card that traced rays pass (EIMapActor.cpp sets the parameter).
TRACED_LEAF_SUN = 0.4

# A leaf card is a solid sheet where a crown is leaves and gaps: to the sun's rays the tiers below it were in full
# shade (the lower half of a fir near black). For traced rays (the hit shaders: sun shadow, bounces) a leaf texel is
# open in Pass of the card's cells, a fixed pattern LEAF_SUN_CELLS to a texture side, so the shade under leaves is
# lighter and dappled. The drawn card keeps its cut-out; bark (leaf mask 0) stays closed.
LEAF_SUN_CELLS = 64.0
LEAF_SUN_HLSL = """
float2 cell = floor(UV * Cells);
float h = frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
return Leaf > 0.5 && h < Pass ? 0.0 : Alpha;
"""


def still_card_facing(m):
    # The normal node of flora's cards under real-time path tracing.
    return custom_node(m, FIGURE_STILL_CARD_FACING_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "N": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -800, -250), ""),
        "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -800, -150), ""),
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -800, 50), "")}, -500, -200, "EI card facing")


def leaf_texel(m, collection):
    # The leaf mask (R) for the card's normal: foliage only; other cards keep the closed surface's sign.
    if not collection:
        return (constant(m, 0.0, -800, -20), "")
    mask = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1000, -20)
    mask.set_editor_property("parameter_name", "LeafMask")
    mask.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    return (custom_node(m, "return Texture2DSample(LeafMask, LeafMaskSampler, UV).r;", unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "LeafMask": (mask, ""),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1000, 40), "")}, -800, -20, "EI leaf for the normal"), "")


def path_traced_facing(m, normal, masked):
    # CL-49, 19 November 2026: the stock path tracer multiplies a world-space material normal by TwoSidedSign once
    # more (PathTracingMaterialHitShader.usf), so the viewer-facing normal above pointed away on a back face and
    # an inner shoulder shell rendered black. Its input is the normal the tracer turns to the viewed side itself.
    # Foliage keeps its tuned path-traced cards (leaf-crowns-2026-11-12) and does not come here.
    if masked:
        # The card's chosen side, pre-multiplied by the sign the tracer applies again.
        traced = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -450, -350)
        MEL.connect_material_expressions(normal[0], normal[1], traced, "A")
        MEL.connect_material_expressions(MEL.create_material_expression(m, unreal.MaterialExpressionTwoSidedSign, -650, -400), "", traced, "B")
    else:
        traced = MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -450, -350)
        # A smooth FIG corner can point away from the eye on a visible face. Keep the
        # reconstructed normal in the view hemisphere continuously, as in path_trace.hlsl.
        facing = custom_node(m, """
if (Reconstruct <= 0.0) return N;
float3 n = normalize(N), v = normalize(V);
return normalize(n + v * max(0.05 - dot(n, v), 0.0));
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
            "N": normal,
            "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -800, -400), ""),
            "Reconstruct": (collection_param(m, arena_collection(), "ReconstructedFigureNormals", -800, -500), ""),
        }, -450, -250, "EI ray reconstruction grazing normal")
        normal = (facing, "")
    switch = MEL.create_material_expression(m, unreal.MaterialExpressionPathTracingQualitySwitch, -300, -300)
    MEL.connect_material_expressions(normal[0], normal[1], switch, "Normal")
    MEL.connect_material_expressions(traced, "", switch, "PathTraced")
    return (switch, "")


def figure(name, masked, collection=None, stealth=False, fade=False, still=False, one_sided=False):
    # The remake's figures: two-sided, Lambert-like (rough, low specular),
    # alpha-tested at 0.5 when the texture has transparency. With the wind
    # collection: the swaying flora variant (M_EIFigureFoliage). stealth: the
    # invisible unit's variant (M_EIFigureStealth), masked by FIGURE_STEALTH_HLSL
    # with the opaque figure's normals.
    m = fresh_material(name)
    m.set_editor_property("two_sided", not one_sided)
    opacity = None  # what feeds the opacity mask, for the traced rays' variant of it
    # Figures are drawn through instanced static mesh components.
    m.set_editor_property("used_with_instanced_static_meshes", True)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED if masked or stealth or fade else unreal.BlendMode.BLEND_OPAQUE)
    if masked or stealth or fade:
        m.set_editor_property("opacity_mask_clip_value", 0.5)
    tex_object = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1000, 0)
    tex_object.set_editor_property("parameter_name", "Tex")
    tex_object.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
    sharp = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, 150)
    sharp.set_editor_property("parameter_name", "Sharp")
    sharp.set_editor_property("default_value", 0.0)
    fetch = custom_node(m, FIGURE_FETCH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
        "Tex": (tex_object, ""), "Sharp": (sharp, ""),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1000, 250), "")}, -800, 0, "EI figure fetch")
    fetch = figure_wounds(m, fetch)
    rgb_mask = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -650, 0)
    for channel, on in (("r", True), ("g", True), ("b", True), ("a", False)):
        rgb_mask.set_editor_property(channel, on)
    MEL.connect_material_expressions(fetch, "", rgb_mask, "")
    alpha_mask = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -650, 100)
    for channel, on in (("r", False), ("g", False), ("b", False), ("a", True)):
        alpha_mask.set_editor_property(channel, on)
    MEL.connect_material_expressions(fetch, "", alpha_mask, "")
    tint = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -600, 250)
    tint.set_editor_property("parameter_name", "Tint")
    tint.set_editor_property("default_value", unreal.LinearColor(1, 1, 1, 1))
    mul = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -300, 0)
    MEL.connect_material_expressions(rgb_mask, "", mul, "A")
    MEL.connect_material_expressions(tint, "RGB", mul, "B")
    if stealth:
        stealth_on = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, 1000)
        stealth_on.set_editor_property("parameter_name", "Stealth")
        stealth_on.set_editor_property("default_value", 0.0)
        alpha_test = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, 1100)
        alpha_test.set_editor_property("parameter_name", "AlphaTest")
        alpha_test.set_editor_property("default_value", 0.0)
        door = custom_node(m, FIGURE_STEALTH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
            "Alpha": (alpha_mask, ""), "Stealth": (stealth_on, ""), "AlphaTest": (alpha_test, "")}, -450, 1000, "EI stealth screen door")
        MEL.connect_material_property(door, "", unreal.MaterialProperty.MP_OPACITY_MASK)
    if fade:
        # A chunk wears this variant while one of its objects fades (cam_see_through).
        fade_tex = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1000, 1200)
        fade_tex.set_editor_property("parameter_name", "ObjectFade")
        fade_tex.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
        cut = (alpha_mask, "") if masked else (constant(m, 1.0, -1000, 1300), "")
        door = custom_node(m, FIGURE_FADE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
            "Alpha": cut, "ObjectFade": (fade_tex, ""), "Thin": (constant(m, 1.0 if masked else 0.0, -1000, 1500), ""),
            "Id": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -1000, 1400), "")}, -450, 1200, "EI camera fade")
        shadow = MEL.create_material_expression(m, unreal.MaterialExpressionShadowReplace, -250, 1200)
        MEL.connect_material_expressions(door, "", shadow, "Default")
        MEL.connect_material_expressions(cut[0], cut[1], shadow, "Shadow")
        MEL.connect_material_property(shadow, "", unreal.MaterialProperty.MP_OPACITY_MASK)
        opacity = (shadow, "")
    surface_normal = None
    if masked and fade:
        m.set_editor_property("tangent_space_normal", False)
        if still:
            facing = still_card_facing(m)
        else:
            facing = custom_node(m, FIGURE_CARD_FACING_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
                "N": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -800, -250), ""),
                "Sign": (MEL.create_material_expression(m, unreal.MaterialExpressionTwoSidedSign, -800, -100), ""),
                "Fill": (collection_param(m, arena_collection(), "Fill", -800, -50), ""),
                "Leaf": leaf_texel(m, collection),
                "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -800, -150), "")}, -500, -200, "EI card facing")
        normal = (facing, "")
        if not collection:
            surface_normal = path_traced_facing(m, normal, True)
    elif masked:
        MEL.connect_material_property(alpha_mask, "", unreal.MaterialProperty.MP_OPACITY_MASK)
        opacity = (alpha_mask, "")
        # Alpha-tested cards (leaves, bushes, fences): the stored normal turned
        # to the viewed side, as Godot's cull_disabled FRONT_FACING flip does,
        # but by the view instead of the winding: many original cards store
        # their normal on the back of the face (the original lights per vertex
        # under an ambient floor), which faced canopies seen from above to the
        # ground. A world-space normal; the engine adds no back-face flip to it.
        m.set_editor_property("tangent_space_normal", False)
        if still:
            facing = still_card_facing(m)
        else:
            facing = custom_node(m, FIGURE_CARD_FACING_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
                "N": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -800, -250), ""),
                "Sign": (MEL.create_material_expression(m, unreal.MaterialExpressionTwoSidedSign, -800, -100), ""),
                "Fill": (collection_param(m, arena_collection(), "Fill", -800, -50), ""),
                "Leaf": leaf_texel(m, collection),
                "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -800, -150), "")}, -500, -200, "EI card facing")
        normal = (facing, "")
        if not collection:
            surface_normal = path_traced_facing(m, normal, True)
    else:
        # gfx_ground_contact: a world-space normal, the vertex normal turned to
        # the viewed side as the engine's two-sided tangent space does.
        m.set_editor_property("tangent_space_normal", False)
        flip = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -500, -200)
        MEL.connect_material_expressions(MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -800, -250), "", flip, "A")
        MEL.connect_material_expressions(MEL.create_material_expression(m, unreal.MaterialExpressionTwoSidedSign, -800, -150), "", flip, "B")
        normal = (flip, "")
        surface_normal = path_traced_facing(m, normal, False)
    if surface_normal is None:
        surface_normal = normal
    # gfx_materials (surface_materials.gd): the atlas family's roughness and
    # metalness; its highlight strength drives the specular (0.1 + 0.4 x highlight).
    surface = {}
    for param, value, prop, y in (("Roughness", 1.0, unreal.MaterialProperty.MP_ROUGHNESS, 200),
                                  ("Specular", 0.1, unreal.MaterialProperty.MP_SPECULAR, 300),
                                  ("Metallic", 0.0, unreal.MaterialProperty.MP_METALLIC, 400)):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, y)
        node.set_editor_property("parameter_name", param)
        node.set_editor_property("default_value", value)
        surface[param] = node
    # Units (unit_model.gd _compose_surface): the composed surface atlas
    # (RGB = highlight, roughness, metalness) per texel where SurfaceOn.
    surface_tex = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1000, 600)
    surface_tex.set_editor_property("parameter_name", "Surface")
    surface_tex.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    surface_on = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, 700)
    surface_on.set_editor_property("parameter_name", "SurfaceOn")
    surface_on.set_editor_property("default_value", 0.0)
    # Under real-time path tracing every object has the remake's calibrated dielectric: water_raytrace_scene.gd
    # surface_profile gives 0.5, f0 0.08 x 0.5 in path_trace.hlsl. The highlight gain above is the raster light's.
    traced_specular = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1000, 900)
    traced_specular.set_editor_property("parameter_name", "TracedSpecular")
    traced_specular.set_editor_property("default_value", 0.0)
    response = custom_node(m, FIGURE_SURFACE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "R": (surface["Roughness"], ""), "S": (surface["Specular"], ""), "M": (surface["Metallic"], ""),
        "Traced": (traced_specular, ""),
        "Surface": (surface_tex, ""), "On": (surface_on, ""),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1000, 800), "")},
        -150, 300, "EI unit surface response",
        (("Spec", unreal.CustomMaterialOutputType.CMOT_FLOAT1), ("Metal", unreal.CustomMaterialOutputType.CMOT_FLOAT1)))
    lighting_normal = normal
    rough, metal = (response, ""), (response, "Metal")
    if not collection and not stealth:
        detail = figure_relief(m, surface_tex, response, normal, surface_normal)
        surface_normal = (detail, "")
        lighting_normal = (mobile_pick(m, detail, "LightingNormal", normal[0], normal[1], 120, 3100), "")
        rough, metal = (detail, "Rough"), (detail, "Metal")
    # OrderMarks._lighten (quest light carriers): white on the emissive, the
    # albedo added to the lighting while Lit is 1.
    lit = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, -350)
    lit.set_editor_property("parameter_name", "Lit")
    lit.set_editor_property("default_value", 0.0)
    glow = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -150, -350)
    MEL.connect_material_expressions(mul, "", glow, "A")
    MEL.connect_material_expressions(lit, "", glow, "B")
    arena_snow = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, 1100)
    arena_snow.set_editor_property("parameter_name", "ArenaSnow")
    arena_snow.set_editor_property("default_value", 0.0)
    snow_color = custom_node(m, "return lerp(Col, float3(0.82,0.89,0.95), saturate(On) * smoothstep(0.42,0.82,normalize(N).z) * 0.94);", unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (mul, ""), "On": (arena_snow, ""), "N": normal}, -150, 1100, "EI arena snow caps")
    arena_set = arena_collection()
    arena_lit = custom_node(m, ARENA_FIGURE_RESPONSE_HLSL.replace("EI_OBJECTS_COEFF", "Coeff"), unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (snow_color, ""), "N": lighting_normal, "Fill": (collection_param(m, arena_set, "Fill", -300, 1300), ""),
        "ToSun": (collection_param(m, arena_set, "ToSun", -300, 1400), ""), "SunC": (collection_param(m, arena_set, "SunLight", -300, 1500), ""),
        "Amb": (collection_param(m, arena_set, "AmbientLight", -300, 1600), ""),
        "Coeff": (collection_param(m, arena_set, "ObjectsLightingCoeff", -300, 1700), "")}, 0, 1200, "EI arena figure light",
        (("Glow", unreal.CustomMaterialOutputType.CMOT_FLOAT3),))
    glow_sum = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, 100, -350)
    MEL.connect_material_expressions(glow, "", glow_sum, "A")
    MEL.connect_material_expressions(arena_lit, "Glow", glow_sum, "B")
    hero_glow = classic_hero_figure(m, snow_color, arena_set)
    emissive = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, 250, -350)
    MEL.connect_material_expressions(glow_sum, "", emissive, "A")
    MEL.connect_material_expressions(hero_glow, "", emissive, "B")
    MEL.connect_material_property(emissive, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    # A unit drawn in white under path tracing (selection, quest light): its traced light x 1.35, as the base colour
    # (scene_raytrace_shader.gd reflected *= 1.0 + 0.35 * unit_highlight; ei::gfx::tracedLight sets TracedLight).
    traced_light = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, 0, 1500)
    traced_light.set_editor_property("parameter_name", "TracedLight")
    traced_light.set_editor_property("default_value", 1.0)
    lifted = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, 150, 1250)
    MEL.connect_material_expressions(arena_lit, "", lifted, "A")
    MEL.connect_material_expressions(traced_light, "", lifted, "B")
    outputs = [(lifted, ""), surface_normal, rough, (response, "Spec")]
    if GROUND_RVT:
        outputs = ground_contact(m, *outputs)
    # Phones (records/android-rp5-2026-11-08.md): texture x tint, matte and without specular (Godot's units have none),
    # and the figure's own normal: the ground contact band samples the ground's virtual texture per pixel.
    outputs = [(mobile_pick(m, outputs[0][0], outputs[0][1], lifted, "", 300, 0), ""),
               (mobile_pick(m, outputs[1][0], outputs[1][1], normal[0], normal[1], 300, 50), ""),
               (mobile_constant(m, outputs[2][0], outputs[2][1], 1.0, 300, 100), ""),
               (mobile_constant(m, outputs[3][0], outputs[3][1], 0.0, 300, 200), "")]
    for (node, pin), prop in zip(outputs, (unreal.MaterialProperty.MP_BASE_COLOR, unreal.MaterialProperty.MP_NORMAL,
                                           unreal.MaterialProperty.MP_ROUGHNESS, unreal.MaterialProperty.MP_SPECULAR)):
        MEL.connect_material_property(node, pin, prop)
    MEL.connect_material_property(mobile_constant(m, metal[0], metal[1], 0.0, 300, 300), "", unreal.MaterialProperty.MP_METALLIC)
    if collection:
        # gfx_foliage_light (gfx.gd light()): sunlight through the leaves as the
        # engine's two-sided foliage transmission, albedo x the leaf mask (R) x
        # FigureLeaf 0.75 x LeafGain 0.22; bark (mask 0) stays opaque.
        m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        # The mask is linear: a texture object read in a Custom node (the
        # sampler type of a sample node would have to match the default).
        mask = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -800, 500)
        mask.set_editor_property("parameter_name", "LeafMask")
        mask.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
        leaf = custom_node(m, "return Texture2DSample(LeafMask, LeafMaskSampler, UV).r;", unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
            "LeafMask": (mask, ""),
            "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -800, 600), "")}, -500, 500, "EI leaf mask")
        through = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -300, 500)
        MEL.connect_material_expressions(mul, "", through, "A")
        MEL.connect_material_expressions(leaf, "", through, "B")
        gain = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -150, 500)
        MEL.connect_material_expressions(through, "", gain, "A")
        leaf_gain = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, 600)
        leaf_gain.set_editor_property("parameter_name", "LeafGain")
        leaf_gain.set_editor_property("default_value", TRACED_LEAF_SHARE if still else 0.75 * 0.22)
        MEL.connect_material_expressions(leaf_gain, "", gain, "B")
        MEL.connect_material_property(gain, "", unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
        if still:
            # path_trace.hlsl bsdf: a thin leaf divides its diffuse energy between the two
            # sides, so what it passes it does not reflect. The tracer's share is 0.40; this
            # port's is ei::gfx::TracedLeafShare (EIMapActor.cpp sets both parameters).
            leaf_split = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, 700)
            leaf_split.set_editor_property("parameter_name", "LeafSplit")
            leaf_split.set_editor_property("default_value", TRACED_LEAF_SHARE)
            reflected = custom_node(m, "return Col * (1.0 - Split * Leaf);", unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
                "Col": outputs[0], "Leaf": (leaf, ""), "Split": (leaf_split, "")}, -150, 350, "EI leaf reflection")
            MEL.connect_material_property(reflected, "", unreal.MaterialProperty.MP_BASE_COLOR)
        if still and opacity:
            leaf_sun = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, 800)
            leaf_sun.set_editor_property("parameter_name", "LeafSun")
            leaf_sun.set_editor_property("default_value", TRACED_LEAF_SUN)
            open_cells = custom_node(m, LEAF_SUN_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
                "Alpha": opacity, "Leaf": (leaf, ""), "Pass": (leaf_sun, ""), "Cells": (constant(m, LEAF_SUN_CELLS, -300, 900), ""),
                "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -300, 1000), "")}, -150, 800, "EI leaf sun")
            traced = MEL.create_material_expression(m, unreal.MaterialExpressionRayTracingQualitySwitch, 0, 800)
            MEL.connect_material_expressions(opacity[0], opacity[1], traced, "Normal")
            MEL.connect_material_expressions(open_cells, "", traced, "RayTraced")
            MEL.connect_material_property(traced, "", unreal.MaterialProperty.MP_OPACITY_MASK)
        # still: flora under real-time path tracing. NvRTX lights a surface with this
        # world position offset far too dark (bark near black), whatever the sway's size.
        if not still:
            sway(m, collection)
    return m


# gfx_weather_surfaces (TERRAIN_SHADER rain, ei::surface::groundWetness) and
# gfx_rain_puddles (gfx.gd ei_puddle_mask, ei::surface::puddleMask): wet ground
# darkens by mix(0.23, 0.08, grass) and glosses; nearly level wet ground away
# from grass collects pools (the macro noise field in Macro's alpha) at
# roughness 0.07, mirrored by the engine's reflections. Grass is the ground
# traits' (Traits.z); snow, ice, lava (TerrainCells ground 9 / 10 / 12 / 13,
# liquid ground 13) stay dry and ground under the liquid surface fades out
# over -0.04 .. 0.10 m; under scenery (RainCover, the highest solid triangle
# per 1 m cell) by 1 - smoothstep(0.08, 0.40, cover - z). Returns the colour;
# Rough, Spec.
TERRAIN_WET_HLSL = """
float up = abs(normalize(N).z);
float grass = Traits.z;
// Snow, ice, lava and ground under water keep their own appearance.
float exposed = 1.0;
int2 ci = int2(floor(float2(P.x, -P.y) / 100.0));
if (CellSize.x > 0.5 && all(ci >= 0) && ci.x < int(CellSize.x) && ci.y < int(CellSize.y)) {
	float4 cell = Cells.Load(int3(ci, 0));
	int g = int(cell.g + 0.5);
	exposed = (g == 9 || g == 10 || g == 12 || g == 13 || int(cell.b + 0.5) == 13) ? 0.0 : smoothstep(-0.04, 0.10, P.z / 100.0 - cell.r);
	exposed *= 1.0 - smoothstep(0.08, 0.40, Cover.Load(int3(ci, 0)).r - P.z / 100.0);
}
float wet = Wet * exposed * smoothstep(0.05, 0.65, up);
float3 c = Col * (1.0 - wet * lerp(0.23, 0.08, grass));
// Dry: the ground relief maps' roughness and highlight (Surf.y, Surf.z; 1 and 0 without them).
Rough = lerp(Surf.y, lerp(0.35, 0.65, grass), wet);
Spec = lerp(DrySpec + 0.23 * Surf.z, 0.1 + 0.15 * lerp(1.0, 0.25, grass), wet);  // up to water's F0 0.02 (the remake's highlight is 0.22 x)
float amount = smoothstep(0.35, 0.95, wet) * smoothstep(0.94, 0.995, up) * (1.0 - grass);
if (amount > 0.0) {
	float2 p = P.xy / 100.0;
	float broad = Texture2DSampleLevel(Macro, MacroSampler, float2(p.x * 0.017 + p.y * 0.011 + 0.31, p.y * 0.017 - p.x * 0.011 + 0.67), 0).a;
	float2 uv = float2(p.x * 0.14 + (broad - 0.5) * 0.5, p.y * 0.14 + (0.73 * broad - 0.365) * 0.5);
	float depth = Texture2DSampleLevel(Macro, MacroSampler, uv, 0).a + (broad - 0.5) * 0.32;
	float puddle = PuddleOn * amount * smoothstep(lerp(0.91, 0.76, wet), lerp(0.99, 0.90, wet), depth);
	c = lerp(c, Col * 0.72, puddle);
	Rough = lerp(Rough, 0.07, puddle);
	Spec = lerp(Spec, 0.25, puddle);
}
return c;
"""


# gfx_terrain Detailed ground (terrain.gd fragment over ground_surface_shader.gd
# ground_sample and terrain_transition_shader.gd FUNCTIONS / JUNCTION_FUNCTIONS).
# TerrainTiles: the land tile code and ground type per 2 m tile (the tile's
# x, y in UV1); the tile-local coordinate is recovered from the mesh UV exactly as terrain.gd
# does. The authored tile is blended with its neighbours within 0.12 of each
# edge (blend_edges); TransitionTiles (exact float RGBA: r / g donor slots + 1,
# b corner bits, guards, types and junction influence, a the family pair; the
# junction metadata in the lower half) blends the two (or up to four) donor
# tiles, mirrored at whole-tile boundaries, along the warped corner weights with
# the remake's noise, height and softness scoring. Traits (stone, soft, grass,
# ice) follow the blend. Four ground samples 1.5 source texels away give the
# relief slope on the tile's surface gradient frame (Nrm, world space) and
# bound the colour sharpening. Height comes from the packed material relief
# or the painted detail when a tile has no recognized material.
# Size: tile grid width, height, junctions (1) + transition rows (2), packed height enabled.
# Painted relief uses the tile axes on the vertex normal's plane. Cliff color
# and relief use the wall field (ei::cliffs::slopeField, CliffFlat g, b, a) so
# the projected rock blends continuously across terrain triangles.
TERRAIN_GROUND_HLSL = """
float3 n = normalize(N);
Nrm = n;
Traits = float4(0.0, 0.0, smoothstep(0.02, 0.12, Col.g - max(Col.r, Col.b)), 0.0);
Planes = float3(0.0, 0.0, 0.0);
Smooth = n;
// gfx_terrain_surface: (sand x coverage, dry roughness, highlight, coverage).
Surf = float4(0.0, 1.0, 0.0, 0.0);
// Godot world space (x = EI x, y = EI z, z = -EI y) and its screen derivatives.
float3 gw = float3(P.x, P.z, P.y) / 100.0;
float3 gwx = ddx(gw), gwy = ddy(gw);
if (Size.x < 0.5) {
	return Col;
}
struct EICliffProj { float4 uv; float4 gx; float4 gy; float blend; };
struct EITr {
	float2 turn(float2 p, int r) {
		if (r == 1) return float2(-p.y, p.x);
		if (r == 2) return -p;
		if (r == 3) return float2(p.y, -p.x);
		return p;
	}
	float noise(float2 p) {
		float2 c = floor(p); float2 f = frac(p); f = f * f * (3.0 - 2.0 * f);
		float4 q = float4(dot(c, float2(127.1, 311.7)), dot(c + float2(1, 0), float2(127.1, 311.7)),
			dot(c + float2(0, 1), float2(127.1, 311.7)), dot(c + float2(1, 1), float2(127.1, 311.7)));
		float4 h = frac(sin(q) * 43758.5453);
		return lerp(lerp(h.x, h.y, f.x), lerp(h.z, h.w, f.x), f.y);
	}
	float lattice(int2 c) {
		uint h = uint(c.x) * 73856093u ^ uint(c.y) * 19349663u;
		h ^= h >> 16u; h *= 0x7feb352du; h ^= h >> 15u; h *= 0x846ca68bu; h ^= h >> 16u;
		return float(h & 16777215u) / 16777215.0;
	}
	float jnoise(float2 p) {
		int2 c = int2(floor(p)); float2 f = frac(p); f = f * f * (3.0 - 2.0 * f);
		return lerp(lerp(lattice(c), lattice(c + int2(1, 0)), f.x), lerp(lattice(c + int2(0, 1)), lattice(c + int2(1, 1)), f.x), f.y);
	}
	float weight(float4 row, float2 p, int fb, int packed) {
		int pr = int(row.a + 0.5); int a = pr & 63; int b = pr >> 6;
		if (a == b) return b == fb ? 1.0 : 0.0;
		int bits = packed & 15;
		float4 w = float4(bits & 1, (bits >> 1) & 1, (bits >> 2) & 1, (bits >> 3) & 1);
		float k = lerp(lerp(w.x, w.y, p.x), lerp(w.z, w.w, p.x), p.y);
		return b == fb ? k : 1.0 - k;
	}
	bool pairOf(float4 row, int pr) {
		int other = int(row.a + 0.5); int fam = other & 63;
		return other == pr || (fam > 0 && fam == (other >> 6) && (fam == (pr & 63) || fam == (pr >> 6)));
	}
	float guard(int bits, float2 p) {
		float k = 1.0;
		if ((bits & 1) != 0) k *= smoothstep(0.15, 0.40, p.x);
		if ((bits & 2) != 0) k *= smoothstep(0.15, 0.40, 1.0 - p.x);
		if ((bits & 4) != 0) k *= smoothstep(0.15, 0.40, p.y);
		if ((bits & 8) != 0) k *= smoothstep(0.15, 0.40, 1.0 - p.y);
		if ((bits & 16) != 0) k *= smoothstep(0.15, 0.40, max(p.x, p.y));
		if ((bits & 32) != 0) k *= smoothstep(0.15, 0.40, max(1.0 - p.x, p.y));
		if ((bits & 64) != 0) k *= smoothstep(0.15, 0.40, max(p.x, 1.0 - p.y));
		if ((bits & 128) != 0) k *= smoothstep(0.15, 0.40, max(1.0 - p.x, 1.0 - p.y));
		return k;
	}
	float4 jweights(float4 md, float2 p) {
		int corners = int(md.g) & 255;
		float4 kernel = float4((1.0 - p.x) * (1.0 - p.y), p.x * (1.0 - p.y), (1.0 - p.x) * p.y, p.x * p.y);
		float4 w = 0;
		// FXC cannot store to a dynamically indexed float4 lane. Add each
		// corner's bilinear weight to its family with a component mask.
		[unroll] for (int k = 0; k < 4; ++k) {
			int slot = (corners >> (k * 2)) & 3;
			w += kernel[k] * float4(slot == 0, slot == 1, slot == 2, slot == 3);
		}
		return w;
	}
	float dominance(float4 w) {
		return 1.0 - smoothstep(0.82, 1.0, max(max(w.x, w.y), max(w.z, w.w)));
	}
	// GH-344. A neighbouring cell contributes only to a pixel that straddles its edge.
	// A fixed 12% apron reflected visible details several texels into the adjacent tile.
	float2 edgeWeight(float2 p, float2 dx, float2 dy) {
		float2 span = clamp(0.5 * (abs(dx) + abs(dy)), 1e-5, 0.12);
		return 0.5 * (1.0 - smoothstep(0.0, span, min(p, 1.0 - p)));
	}
	// Colour and relief use the same rotated 48/64 square, including on HD atlases.
	// extendTileEdges supplies the filter footprint outside it. Never reflect a second
	// copy of the painting, or reach an unrelated cell through a coarse mip.
	float2 tileUv(int t, int r, float2 p, float2 dx, float2 dy, out float2 gx, out float2 gy) {
		const float border = 0.125, interior = 0.75;
		float2 local = border + (0.5 + turn(saturate(p) - 0.5, r)) * interior;
		float2 origin = float2(t % 8, 7 - t / 8);
		gx = turn(dx, r) * interior / 8.0; gy = turn(dy, r) * interior / 8.0;
		float shrink = min(1.0, (border / 8.0) / max(max(length(gx), length(gy)), 1e-8));
		gx *= shrink; gy *= shrink;
		return (origin + float2(local.x, 1.0 - local.y)) / 8.0;
	}
	// ground_surface_shader.gd tile_sample on the packed atlas: (code >> 6) &
	// 255 is its row of AtlasCount; 8 x 8 tiles of 64 px with 8 px borders.
	float4 tile(Texture2D A, SamplerState S, float count, float packed, float2 p, float2 dx, float2 dy) {
		int code = int(packed + 0.5);
		int t = code & 63; int r = (code >> 14) & 3; float atlas = float((code >> 6) & 255);
		float2 gx, gy;
		float2 uv = tileUv(t, r, p, dx, dy, gx, gy);
		float4 texel = A.SampleGrad(S, float2(uv.x, (min(atlas, count - 1.0) + uv.y) / count),
			float2(gx.x, -gx.y / count), float2(gy.x, -gy.y / count));
		// Opaque alpha marks tiles whose authored material is unknown.
		if (!materialHeights || texel.a >= 1.0)
			texel.a = sqrt(max(dot(texel.rgb, float3(0.2126, 0.7152, 0.0722)), 0.0));
		return texel;
	}
	// terrain_surface_maps.gd / ground_surface_shader.gd surface_texel: the
	// derived map at the colour's own coordinates and footprint; its slope
	// (atlas pixel axes) turned back to the tile-local p.
	float4 relief(Texture2D R, SamplerState RS, float count, float packed, float2 p, float2 dx, float2 dy) {
		int code = int(packed + 0.5);
		int t = code & 63; int r = (code >> 14) & 3; float atlas = float((code >> 6) & 255);
		float2 gx, gy;
		float2 uv = tileUv(t, r, p, dx, dy, gx, gy);
		float4 s = R.SampleGrad(RS, float2(uv.x, (min(atlas, count - 1.0) + uv.y) / count), float2(gx.x, -gx.y / count), float2(gy.x, -gy.y / count));
		float2 slope = (s.rg * 2.0 - 1.0) * 0.6;  // SLOPE_RANGE
		return float4(turn(float2(slope.x, -slope.y), (4 - r) % 4), s.b, s.a);
	}
	// ground_surface: the same tile ownership and edge blending as original().
	float4 surface(Texture2D R, SamplerState RS, Texture2D In, int2 cell, float2 p, float2 dx, float2 dy) {
		int2 shift = int2(floor(p)); cell += shift; p -= float2(shift);
		float4 s = relief(R, RS, layers, info(In, cell).r, p, dx, dy);
		float2 w = edgeWeight(p, dx, dy);
		int2 st = int2(p.x < 0.5 ? -1 : 1, p.y < 0.5 ? -1 : 1);
		if (w.x > 0.0) s = lerp(s, relief(R, RS, layers, info(In, cell + int2(st.x, 0)).r, p - float2(st.x, 0.0), dx, dy), w.x);
		if (w.y > 0.0) {
			float4 o = relief(R, RS, layers, info(In, cell + int2(0, st.y)).r, p - float2(0.0, st.y), dx, dy);
			if (w.x > 0.0) o = lerp(o, relief(R, RS, layers, info(In, cell + st).r, p - float2(st), dx, dy), w.x);
			s = lerp(s, o, w.y);
		}
		return s;
	}
	// surface_coverage: synthesized transition colour has no derived map and
	// keeps its painted relief, faded over one tile, never at a tile edge.
	float owned(Texture2D Tl, int2 c) { float4 r = rowAt(Tl, c); return (r.a < 0.5 || r.r == r.g) ? 1.0 : 0.0; }
	float coverage(Texture2D Tl, bool rows, int2 cell, float2 p) {
		if (!rows) return 1.0;
		float2 g = float2(cell) + p - 0.5;
		int2 b = int2(floor(g)); float2 f = g - float2(b);
		return lerp(lerp(owned(Tl, b), owned(Tl, b + int2(1, 0)), f.x), lerp(owned(Tl, b + int2(0, 1)), owned(Tl, b + int2(1, 1)), f.x), f.y);
	}
	float4 fill(Texture2D A, SamplerState S, float count, float slot, float2 grid, float2 dx, float2 dy) {
		float2 phase = frac(grid * 0.5); float2 p = 1.0 - abs(phase * 2.0 - 1.0);
		float2 dir = float2(phase.x < 0.5 ? 1.0 : -1.0, phase.y < 0.5 ? 1.0 : -1.0);
		return tile(A, S, count, slot - 1.0, p, dx * dir, dy * dir);
	}
	int W, H; bool junctions, materialHeights; float layers;
	float upFull, upNone;  // the steep treatment's up: full at or below upFull, none from upNone (cos 45 / 30, or 55 / 40)
	// ground_surface_shader.gd tile_traits: stone, soft ground, grass, ice.
	float4 traitsOf(float type) {
		int g = int(type + 0.5);
		return float4((g == 2 || g == 4 || g == 15) ? 1.0 : 0.0, (g == 3 || g == 9 || g == 12) ? 1.0 : 0.0,
			(g == 0 || g == 5 || g == 11) ? 1.0 : 0.0, g == 10 ? 1.0 : 0.0);
	}
	float4 info(Texture2D In, int2 c) { return In.Load(int3(clamp(c, int2(0, 0), int2(W - 1, H - 1)), 0)); }
	float4 rowAt(Texture2D Tl, int2 c) { return (any(c < 0) || c.x >= W || c.y >= H) ? float4(0, 0, 0, 0) : Tl.Load(int3(c, 0)); }
	float4 jrowAt(Texture2D Tl, int2 c) {
		return (!junctions || any(c < 0) || c.x >= W || c.y >= H) ? float4(0, 0, 0, 0) : Tl.Load(int3(c.x, c.y + H, 0));
	}
	// ground_sample (blend_edges): the authored tile, with subpixel edge coverage.
	float4 original(Texture2D A, SamplerState S, Texture2D In, int2 cell, float2 p, float2 dx, float2 dy, out float4 traits) {
		int2 shift = int2(floor(p)); cell += shift; p -= float2(shift);
		float4 inf = info(In, cell);
		float4 c = tile(A, S, layers, inf.r, p, dx, dy);
		traits = traitsOf(inf.g);
		float2 w = edgeWeight(p, dx, dy);
		int2 st = int2(p.x < 0.5 ? -1 : 1, p.y < 0.5 ? -1 : 1);
		if (w.x > 0.0) {
			inf = info(In, cell + int2(st.x, 0));
			c = lerp(c, tile(A, S, layers, inf.r, p - float2(st.x, 0.0), dx, dy), w.x);
			traits = lerp(traits, traitsOf(inf.g), w.x);
		}
		if (w.y > 0.0) {
			inf = info(In, cell + int2(0, st.y));
			float4 o = tile(A, S, layers, inf.r, p - float2(0.0, st.y), dx, dy);
			float4 ot = traitsOf(inf.g);
			if (w.x > 0.0) {
				inf = info(In, cell + st);
				o = lerp(o, tile(A, S, layers, inf.r, p - float2(st), dx, dy), w.x);
				ot = lerp(ot, traitsOf(inf.g), w.x);
			}
			c = lerp(c, o, w.y);
			traits = lerp(traits, ot, w.y);
		}
		return c;
	}
	// terrain_transition_shader.gd FUNCTIONS ground_sample: the pair field.
	float4 pair(Texture2D A, SamplerState S, Texture2D Tl, Texture2D In, int2 cell, float2 p, float2 dx, float2 dy, out float4 traits) {
		float4 o = original(A, S, In, cell, p, dx, dy, traits);
		int2 shift = int2(floor(p)); cell += shift; p -= float2(shift);
		float4 r = rowAt(Tl, cell);
		if (r.a < 0.5 || r.r == r.g) return o;
		int packed = junctions ? int(r.b) : int(r.b + 0.5);
		int pr = int(r.a + 0.5);
		float amount = guard(packed >> 4, p);
		if (amount <= 0.0) return o;
		float2 grid = float2(cell) + p;
		float2 q = grid + 0.28 * (float2(noise(grid * 0.72 + float2(3.1, -1.7)), noise(grid * 0.72 + float2(-9.2, 7.3))) * 2.0 - 1.0);
		float4 other = rowAt(Tl, int2(floor(q)));
		float w = weight(r, p, pr >> 6, packed);
		amount *= 1.0 - smoothstep(0.82, 1.0, max(w, 1.0 - w));
		if (pairOf(other, pr)) w = weight(other, frac(q), pr >> 6, junctions ? int(other.b) : int(other.b + 0.5));
		amount *= 1.0 - smoothstep(0.82, 1.0, max(w, 1.0 - w));
		float4 a = fill(A, S, layers, r.r, grid, dx, dy);
		float4 b = fill(A, S, layers, r.g, grid, dx, dy);
		float n = noise(grid * 2.6 + float2(17.7, 4.3)) - 0.5;
		float height = clamp(materialHeights ? b.a - a.a : dot(b.rgb - a.rgb, float3(0.2126, 0.7152, 0.0722)), -0.25, 0.25);
		int ta = (packed >> 12) & 15, tb = (packed >> 16) & 15;
		bool soft = ta == 9 || ta == 12 || tb == 9 || tb == 12 || ta == 3 || tb == 3;
		float width = soft ? 0.42 : 0.28;
		float blend = smoothstep(0.5 - width, 0.5 + width, w + 0.16 * n + 0.22 * height);
		traits = lerp(traits, lerp(traitsOf(ta), traitsOf(tb), blend), amount);
		return lerp(o, lerp(a, b, blend), amount);
	}
	// JUNCTION_FUNCTIONS transition_junction_sample.
	float4 junction(Texture2D A, SamplerState S, Texture2D Tl, int2 cell, float2 p, float2 dx, float2 dy, float4 r, float4 md,
			float4 o, float4 ot, out float4 traits) {
		traits = ot;
		float4 jw = jweights(md, p);
		float jg = guard((int(md.g) >> 8) & 255, p);
		float amount = jg * dominance(jw);
		if (amount <= 0.0) return o;
		float2 grid = float2(cell) + p;
		float2 q = grid + 0.28 * jg * (float2(jnoise(grid * 0.72 + float2(3.1, -1.7)), jnoise(grid * 0.72 + float2(-9.2, 7.3))) * 2.0 - 1.0);
		float4 omd = jrowAt(Tl, int2(floor(q)));
		if (omd.r > 0.0) {
			md = omd; r = rowAt(Tl, int2(floor(q)));
			jw = jweights(md, frac(q));
		}
		amount *= dominance(jw);
		if (amount <= 0.0) return o;
		int families = int(md.r); int packed = int(r.b);
		int4 ids = int4(families & 63, (families >> 6) & 63, (families >> 12) & 63, (families >> 18) & 63);
		float4 slots = float4(r.r, r.g, float(int(md.b) & 32767), float(int(md.a) & 32767));
		int4 types = int4((packed >> 12) & 15, (packed >> 16) & 15, (int(md.b) >> 15) & 15, (int(md.a) >> 15) & 15);
		float3 luma = float3(0.2126, 0.7152, 0.0722);
		float4 colors[4];
		float4 heights = 0;
		float4 scores = -9.0;
		float mean = 0.0;
		for (int i = 0; i < 4; ++i) {
			colors[i] = 0;
			if (jw[i] > 0.0) {
				colors[i] = fill(A, S, layers, slots[i], grid, dx, dy);
				heights[i] = materialHeights ? colors[i].a : dot(colors[i].rgb, luma);
				mean += jw[i] * heights[i];
			}
		}
		float strongest = max(max(jw.x, jw.y), max(jw.z, jw.w));
		float contested = min(3.0 * (1.0 - strongest), 1.0);
		for (int j = 0; j < 4; ++j) {
			if (jw[j] > 0.0) {
				float2 seed = float2(float(ids[j]) * 17.31, float(ids[j]) * 29.17);
				float n = jnoise(grid * 2.6 + seed) - 0.5;
				float height = clamp(heights[j] - mean, -0.25, 0.25);
				scores[j] = jw[j] + contested * min(3.0 * jw[j], 1.0) * (0.16 * n + 0.22 * height);
			}
		}
		int first = 0;
		for (int k = 1; k < 4; ++k) {
			if (scores[k] > scores[first]) first = k;
		}
		float soft = 0.0;
		for (int s = 0; s < 4; ++s) {
			if (types[s] == 3 || types[s] == 9 || types[s] == 12) soft += jw[s];
		}
		float depth = lerp(0.28, 0.42, smoothstep(0.0, 0.5, soft));
		float4 shares = max(scores - (scores[first] - depth), 0.0);
		shares *= shares;
		shares /= dot(shares, 1.0);
		float4 c = 0;
		float4 surface = 0;
		for (int m = 0; m < 4; ++m) {
			c += colors[m] * shares[m];
			surface += traitsOf(float(types[m])) * shares[m];
		}
		traits = lerp(ot, surface, amount);
		return lerp(o, c, amount);
	}
	// The transition-aware ground_sample (junction programs; pair-only without junctions).
	float4 ground(Texture2D A, SamplerState S, Texture2D Tl, Texture2D In, bool rows, int2 cell, float2 p, float2 dx, float2 dy, out float4 traits) {
		if (!rows) return original(A, S, In, cell, p, dx, dy, traits);
		if (!junctions) return pair(A, S, Tl, In, cell, p, dx, dy, traits);
		int2 shift = int2(floor(p)); int2 c = cell + shift; float2 q = p - float2(shift);
		float4 r = rowAt(Tl, c);
		int influence = (int(r.b) >> 20) & 15;
		float blend = 0.0;
		float4 md = 0;
		if (r.a != 0.0 && !(r.a > 0.0 && r.r == r.g) && influence != 0) {
			float4 flags = float4(influence & 1, (influence >> 1) & 1, (influence >> 2) & 1, (influence >> 3) & 1);
			blend = smoothstep(0.0, 1.0, lerp(lerp(flags.x, flags.y, q.x), lerp(flags.z, flags.w, q.x), q.y));
			if (blend > 0.0) {
				md = jrowAt(Tl, c);
				if (md.r <= 0.0) blend = 0.0;
			}
		}
		float4 lt = 0;
		float4 legacy = 0;
		if (blend < 1.0) {
			legacy = pair(A, S, Tl, In, cell, p, dx, dy, lt);
			if (blend <= 0.0) { traits = lt; return legacy; }
		}
		float4 ot;
		float4 o = original(A, S, In, c, q, dx, dy, ot);
		float4 j = junction(A, S, Tl, c, q, dx, dy, r, md, o, ot, traits);
		if (blend >= 1.0) return j;
		traits = lerp(lt, traits, blend);
		return lerp(legacy, j, blend);
	}
	// terrain_cliff_shader.gd FUNCTIONS, in Godot world space (x = EI x,
	// y = EI z, z = -EI y). Ct: cliff_tiles, Cf: cliff_flatness, Cb: cliff_blends.
	float cliffEligible(Texture2D Ct, int2 c) {
		if (any(c < 0) || c.x >= W || c.y >= H) return 0.0;
		return Ct.Load(int3(c, 0)).r;
	}
	float cliffGuard(Texture2D Cf, float2 grid) {
		int2 a = clamp(int2(floor(grid)), int2(0, 0), int2(2 * W - 1, 2 * H - 1));
		float2 p = saturate(grid - float2(a));
		float ne = Cf.Load(int3(a + int2(1, 0), 0)).r, sw = Cf.Load(int3(a + int2(0, 1), 0)).r;
		if (p.x + p.y > 1.0) return ne * (1.0 - p.y) + sw * (1.0 - p.x) + Cf.Load(int3(a + int2(1, 1), 0)).r * (p.x + p.y - 1.0);
		return Cf.Load(int3(a, 0)).r * (1.0 - p.x - p.y) + ne * p.x + sw * p.y;
	}
	// ei::cliffs::slopeField, bilinear on the grid: the wall normal's x, y and
	// the steepest face's up at each vertex (the field's r is the guard).
	float3 wallField(Texture2D Cf, float2 grid) {
		int2 a = clamp(int2(floor(grid)), int2(0, 0), int2(2 * W - 1, 2 * H - 1));
		float2 f = saturate(grid - float2(a));
		return lerp(lerp(Cf.Load(int3(a, 0)).gba, Cf.Load(int3(a + int2(1, 0), 0)).gba, f.x),
			lerp(Cf.Load(int3(a + int2(0, 1), 0)).gba, Cf.Load(int3(a + int2(1, 1), 0)).gba, f.x), f.y);
	}
	float3 cliffWeights(Texture2D Ct, Texture2D Cf, int2 cell, float2 p, float3 normal, float eye) {
		if (cliffEligible(Ct, cell) < 0.5) return float3(0, 0, 0);
		float3 n = abs(normalize(normal));
		float side = (1.0 - smoothstep(upFull, upNone, n.y)) * (1.0 - smoothstep(80.0, 140.0, eye));
		if (side <= 0.0) return float3(0, 0, 0);
		side *= 1.0 - smoothstep(0.72, 0.95, min(cliffGuard(Cf, (float2(cell) + p) * 2.0), n.y));
		float2 w = 0.5 * (1.0 - smoothstep(0.0, 0.15, min(p, 1.0 - p)));
		int2 st = int2(p.x < 0.5 ? -1 : 1, p.y < 0.5 ? -1 : 1);
		if (cliffEligible(Ct, cell + int2(st.x, 0)) < 0.5) side *= 1.0 - 2.0 * w.x;
		if (cliffEligible(Ct, cell + int2(0, st.y)) < 0.5) side *= 1.0 - 2.0 * w.y;
		if (cliffEligible(Ct, cell + st) < 0.5) side *= 1.0 - 4.0 * w.x * w.y;
		float2 axes = n.xz * n.xz; axes /= max(axes.x + axes.y, 1e-8);
		axes = max(axes - 0.02, 0.0); axes /= max(axes.x + axes.y, 1e-8);
		return float3(axes.x * side, side, axes.y * side);
	}
	// cliff_noise: value and analytic derivatives on the lattice hash.
	float3 cliffNoise(float2 p) {
		int2 c = int2(floor(p)); float2 f = frac(p), u = f * f * (3.0 - 2.0 * f), d = 6.0 * f * (1.0 - f);
		float a = lattice(c), b = lattice(c + int2(1, 0)), cc = lattice(c + int2(0, 1)), e = lattice(c + int2(1, 1));
		return float3(lerp(lerp(a, b, u.x), lerp(cc, e, u.x), u.y), lerp(b - a, e - cc, u.y) * d.x, lerp(cc - a, e - b, u.x) * d.y);
	}
	float2 cliffTurn(float2 p) { return float2(0.8 * p.x - 0.6 * p.y, 0.6 * p.x + 0.8 * p.y); }
	EICliffProj project(float2 p, float2 dx, float2 dy) {
		float3 nz = cliffNoise(p * 0.43 + float2(7.1, -3.7));
		float2 warp = float2(0.55, -0.385), q = p + warp * (nz.x - 0.5);
		float2 gx = dx + warp * dot(nz.yz * 0.43, dx), gy = dy + warp * dot(nz.yz * 0.43, dy);
		float4 phase = frac(float4(q, cliffTurn(q) + float2(0.37, 0.83)) * 0.5);
		float4 dir = 1.0 - 2.0 * step(0.5, phase);
		EICliffProj r;
		r.uv = 1.0 - abs(phase * 2.0 - 1.0);
		r.gx = float4(gx, cliffTurn(gx)) * dir; r.gy = float4(gy, cliffTurn(gy)) * dir;
		r.blend = 0.15 + 0.7 * smoothstep(0.15, 0.85, cliffNoise(p * 0.63 + float2(-11.3, 4.9)).x);
		return r;
	}
	float3 cliffSample(Texture2D A, SamplerState S, float packed, EICliffProj r) {
		return lerp(tile(A, S, layers, packed, r.uv.xy, r.gx.xy, r.gy.xy).rgb,
			tile(A, S, layers, packed, r.uv.zw, r.gx.zw, r.gy.zw).rgb, r.blend);
	}
	float3 cliffTile(Texture2D A, SamplerState S, float packed, float3 planes, EICliffProj x, EICliffProj z) {
		float3 c = 0;
		if (planes.x > 0.0) c += cliffSample(A, S, packed, x) * planes.x;
		if (planes.z > 0.0) c += cliffSample(A, S, packed, z) * planes.z;
		return c;
	}
	float3 cliffSurface(Texture2D A, SamplerState S, Texture2D In, Texture2D Cb, int2 cell, float2 p, float3 planes, EICliffProj x, EICliffProj z) {
		float4 r = Cb.Load(int3(clamp(cell, int2(0, 0), int2(W - 1, H - 1)), 0));
		if (r.r < 0.5) return cliffTile(A, S, info(In, cell).r, planes, x, z);
		p = smoothstep(0.2, 0.8, saturate(p));
		float4 w = float4((1.0 - p.x) * (1.0 - p.y), p.x * (1.0 - p.y), (1.0 - p.x) * p.y, p.x * p.y);
		float3 colour = 0;
		[unroll] for (int k = 0; k < 4; ++k) {
			[unroll] for (int j = k + 1; j < 4; ++j) {
				if (r[k] == r[j]) { w[k] += w[j]; w[j] = 0.0; }
			}
			if (w[k] > 0.0) colour += cliffTile(A, S, r[k] - 1.0, planes, x, z) * w[k];
		}
		return colour;
	}
	// Steep land the projection leaves out (snow, ice, art the atlas table does not identify), on the
	// projection's slope, distance and crest limits. `up` is the wall field's steepest up, continuous across
	// triangles: the face's cut the colour along triangle edges, as hard shapes. So it also fades over the
	// metre of ground at a wall's foot and top. A projected tile has none of it, fading in toward a neighbour
	// that is not projected exactly as the projection fades out.
	float steepSide(Texture2D Cf, Texture2D Ct, int2 cell, float2 p, float up, float eye) {
		float side = (1.0 - smoothstep(upFull, upNone, up)) * (1.0 - smoothstep(80.0, 140.0, eye));
		if (side <= 0.0) return 0.0;
		side *= 1.0 - smoothstep(0.72, 0.95, min(cliffGuard(Cf, (float2(cell) + p) * 2.0), up));
		if (cliffEligible(Ct, cell) < 0.5) return side;
		float share = 1.0;
		float2 w = 0.5 * (1.0 - smoothstep(0.0, 0.15, min(p, 1.0 - p)));
		int2 st = int2(p.x < 0.5 ? -1 : 1, p.y < 0.5 ? -1 : 1);
		if (cliffEligible(Ct, cell + int2(st.x, 0)) < 0.5) share *= 1.0 - 2.0 * w.x;
		if (cliffEligible(Ct, cell + int2(0, st.y)) < 0.5) share *= 1.0 - 2.0 * w.y;
		if (cliffEligible(Ct, cell + st) < 0.5) share *= 1.0 - 4.0 * w.x * w.y;
		return side * (1.0 - share);
	}
	// Its colour there: the tiles' mean colours (ei::surface::tileMeans), bilinear between tile centres. The
	// tile's picture, stretched 1 / up down the wall, turns to streaks; projected from the side its painted
	// shapes repeat as spots. The mean has neither.
	// CL-8: the share of the fill that takes the tiles' own picture (cliff_tiles G, ei::cliffs::Field::ownFill),
	// bilinear between tile centres as the mean, so a snow or ice neighbour fades to the mean over the tile.
	float steepOwn(Texture2D Ct, int2 cell, float2 p) {
		float2 g = float2(cell) + p - 0.5;
		int2 b = int2(floor(g)); float2 f = g - float2(b);
		int2 hi = int2(W - 1, H - 1);
		float o00 = Ct.Load(int3(clamp(b, int2(0, 0), hi), 0)).g, o10 = Ct.Load(int3(clamp(b + int2(1, 0), int2(0, 0), hi), 0)).g;
		float o01 = Ct.Load(int3(clamp(b + int2(0, 1), int2(0, 0), hi), 0)).g, o11 = Ct.Load(int3(clamp(b + int2(1, 1), int2(0, 0), hi), 0)).g;
		return lerp(lerp(o00, o10, f.x), lerp(o01, o11, f.x), f.y);
	}
	float3 steepMean(Texture2D Tm, int2 cell, float2 p) {
		float2 g = float2(cell) + p - 0.5;
		int2 b = int2(floor(g)); float2 f = g - float2(b);
		int2 hi = int2(W - 1, H - 1);
		float3 m00 = Tm.Load(int3(clamp(b, int2(0, 0), hi), 0)).rgb, m10 = Tm.Load(int3(clamp(b + int2(1, 0), int2(0, 0), hi), 0)).rgb;
		float3 m01 = Tm.Load(int3(clamp(b + int2(0, 1), int2(0, 0), hi), 0)).rgb, m11 = Tm.Load(int3(clamp(b + int2(1, 1), int2(0, 0), hi), 0)).rgb;
		return lerp(lerp(m00, m10, f.x), lerp(m01, m11, f.x), f.y);
	}
	float steepNoise(float3 p) {
		int3 cell = int3(floor(p));
		float3 t = frac(p);
		t = t * t * (3.0 - 2.0 * t);
		float2 plane;
		[unroll] for (int z = 0; z < 2; ++z) {
			int2 a = cell.xy + (cell.z + z) * int2(113, 79);
			float row0 = lerp(lattice(a), lattice(a + int2(1, 0)), t.x);
			float row1 = lerp(lattice(a + int2(0, 1)), lattice(a + int2(1, 1)), t.x);
			plane[z] = lerp(row0, row1, t.y);
		}
		return lerp(plane.x, plane.y, t.z);
	}
	// World-space grain keeps the authored tint and gives vertical faces detail
	// without repeating the tile's painted patches or stretching down the slope.
	float steepDetail(float3 world, float footprint) {
		if (footprint >= 0.28) return 1.0;
		float fade = 1.0 - smoothstep(0.10, 0.28, footprint);
		float grain = (steepNoise(world * 3.5) - 0.5) * 0.28 * fade;
		if (footprint < 0.08) {
			float fineFade = 1.0 - smoothstep(0.025, 0.08, footprint);
			grain += (steepNoise(world * 12.0) - 0.5) * 0.62 * fineFade;
		}
		return 1.0 + grain;
	}
	float3 cliffAlbedo(Texture2D A, SamplerState S, Texture2D In, Texture2D Ct, Texture2D Cb, float3 original, int2 cell, float2 p,
			float3 world, float3 wx, float3 wy, float3 planes) {
		EICliffProj x = (EICliffProj)0, z = (EICliffProj)0;
		if (planes.x > 0.0) x = project(float2(-world.z, world.y) * 0.5, float2(-wx.z, wx.y) * 0.5, float2(-wy.z, wy.y) * 0.5);
		if (planes.z > 0.0) z = project(world.xy * 0.5, wx.xy * 0.5, wy.xy * 0.5);
		float3 own = cliffSurface(A, S, In, Cb, cell, p, planes, x, z);
		float3 colour = own;
		float2 w = 0.5 * (1.0 - smoothstep(0.0, 0.15, min(p, 1.0 - p)));
		int2 st = int2(p.x < 0.5 ? -1 : 1, p.y < 0.5 ? -1 : 1);
		if (w.x > 0.0 && cliffEligible(Ct, cell + int2(st.x, 0)) > 0.5) {
			colour = lerp(colour, cliffSurface(A, S, In, Cb, cell + int2(st.x, 0), p - float2(st.x, 0.0), planes, x, z), w.x);
		}
		if (w.y > 0.0) {
			float3 o = cliffEligible(Ct, cell + int2(0, st.y)) > 0.5 ? cliffSurface(A, S, In, Cb, cell + int2(0, st.y), p - float2(0.0, st.y), planes, x, z) : own;
			if (w.x > 0.0 && cliffEligible(Ct, cell + st) > 0.5) {
				o = lerp(o, cliffSurface(A, S, In, Cb, cell + st, p - float2(st), planes, x, z), w.x);
			}
			colour = lerp(colour, o, w.y);
		}
		return original * (1.0 - planes.y) + colour;
	}
	// CL-8: the same side projection of any tile's own picture (and its neighbours' toward the edges), without the
	// eligibility the wall rock needs: steep land outside the rock keeps its own texture at its real scale. The
	// noise warp and the two turned samples (project) keep its painted shapes from repeating.
	float3 steepAlbedo(Texture2D A, SamplerState S, Texture2D In, Texture2D Cb, int2 cell, float2 p,
			float3 world, float3 wx, float3 wy, float3 planes) {
		EICliffProj x = (EICliffProj)0, z = (EICliffProj)0;
		if (planes.x > 0.0) x = project(float2(-world.z, world.y) * 0.5, float2(-wx.z, wx.y) * 0.5, float2(-wy.z, wy.y) * 0.5);
		if (planes.z > 0.0) z = project(world.xy * 0.5, wx.xy * 0.5, wy.xy * 0.5);
		float3 colour = cliffSurface(A, S, In, Cb, cell, p, planes, x, z);
		float2 w = 0.5 * (1.0 - smoothstep(0.0, 0.15, min(p, 1.0 - p)));
		int2 st = int2(p.x < 0.5 ? -1 : 1, p.y < 0.5 ? -1 : 1);
		if (w.x > 0.0) colour = lerp(colour, cliffSurface(A, S, In, Cb, cell + int2(st.x, 0), p - float2(st.x, 0.0), planes, x, z), w.x);
		if (w.y > 0.0) {
			float3 o = cliffSurface(A, S, In, Cb, cell + int2(0, st.y), p - float2(0.0, st.y), planes, x, z);
			if (w.x > 0.0) o = lerp(o, cliffSurface(A, S, In, Cb, cell + st, p - float2(st), planes, x, z), w.x);
			colour = lerp(colour, o, w.y);
		}
		return colour;
	}
};
EITr T;
T.W = int(Size.x); T.H = int(Size.y); T.junctions = fmod(Size.z, 2.0) > 0.5; T.layers = AtlasCount;
T.materialHeights = Size.w > 0.5;
// CL-8: the steep treatment from 30 degrees, full at 45 (SteepFill 2); -EISteepMeanLook from 40, full at 55.
T.upFull = SteepFill > 1.5 ? 0.70710678 : 0.57357644; T.upNone = SteepFill > 1.5 ? 0.8660254 : 0.76604444;
// The tile (UV1 = its x, y; terrain.gd UV2.y: re-meshed wall vertices may
// leave their tile) and the tile-local point from the mesh UV and the code.
int2 cell = int2(TileId + 0.5);
if (any(cell < 0) || cell.x >= T.W || cell.y >= T.H) {
	return Col;
}
float4 tileInfo = Info.Load(int3(cell, 0));
int code = int(tileInfo.r + 0.5);
int tl = code & 63, rot = (code >> 14) & 3;
float2 origin = float2(tl % 8, 7 - tl / 8);
float2 uv = float2(UV.x, UV.y * AtlasCount - float((code >> 6) & 255));
float2 local = (uv * 8.0 - origin - 0.125) / 0.75;
local = 0.5 + T.turn(float2(local.x, 1.0 - local.y) - 0.5, (4 - rot) % 4);
float2 dx = ddx(local), dy = ddy(local);
float2 p = clamp(local, 0.0, 0.99999);
float3 wall = 0.0;
if (CliffOn > 0.5 || SteepFill > 0.5) {
	wall = T.wallField(CliffFlat, float2(P.x, -P.y) / 100.0);
}
float side2 = dot(wall.xy, wall.xy);
// One slope across shared triangle edges, in the projection's x/up/y axes.
float3 wallNormal = float3(wall.x, sqrt(saturate(1.0 - side2)), wall.y);
#if FEATURE_LEVEL <= FEATURE_LEVEL_ES3_1
// Phones (ES3.1 / Vulkan mobile): the full ground cost 115 ms a frame on the Retroid Pocket 5. They keep the
// plain tile and only the projected wall rock on steep eligible tiles (cliff_albedo, terrain_cliff_shader.gd),
// as Godot's phones show; no transitions, relief or wall normal. Only wall pixels pay for the rock.
if (CliffOn > 0.5) {
	float3 phonePlanes = T.cliffWeights(CliffTiles, CliffFlat, cell, saturate(local), wallNormal, Dist / 100.0);
	Planes = phonePlanes;
	if (phonePlanes.y > 0.0) {
		return T.cliffAlbedo(Atlas, AtlasSampler, Info, CliffTiles, CliffBlends, Col, cell, saturate(local), gw, gwx, gwy, phonePlanes);
	}
}
return Col;
#endif
// Original terrain and the raw probe use the same tile geometry without the enhanced surface.
if (TerrainDetail < 0.5 || (Debug > 0.5 && Debug < 1.5)) {
	Traits = T.traitsOf(tileInfo.g);
	return T.tile(Atlas, AtlasSampler, AtlasCount, float(code), p, dx, dy).rgb;
}
bool rows = Size.z > 1.5;
float4 traits;
float3 c = T.ground(Atlas, AtlasSampler, Tiles, Info, rows, cell, p, dx, dy, traits).rgb;
Traits = traits;
// gfx_terrain_cliffs: the side weights of steep eligible tiles (planes.x on
// the (EI y, EI z) projection, planes.z on (EI x, EI z), y their total).
float3 albedoPlanes = 0;
float3 planes = 0;
if (CliffOn > 0.5) {
	albedoPlanes = T.cliffWeights(CliffTiles, CliffFlat, cell, saturate(local), wallNormal, Dist / 100.0);
#if RAYHITGROUPSHADER || COMPUTESHADER
	planes = albedoPlanes;  // a hit keeps the plain normal
#else
	// The normal's weights use the wall field's direction at its steepest up.
	Smooth = wallNormal.xzy;
	float k = sqrt(saturate(1.0 - wall.z * wall.z) / max(side2, 1e-8));
	planes = T.cliffWeights(CliffTiles, CliffFlat, cell, saturate(local), float3(wall.x * k, wall.z, wall.y * k), Dist / 100.0);
	// Refined wall triangles lean their vertex normals to the contour, their plain
	// neighbours do not: a crease at the shared edge. On a wall the field is the base.
	// The remake's tracer keeps the vertex normal on walls (path_trace.hlsl terrain_material), where the
	// sun on the steeper field left sunlit rock 121 against 100; only Lumen's clamped light needs the field.
	n = normalize(lerp(n, Smooth, planes.y * WallNormal));
	Nrm = n;
#endif
}
Planes = planes;
float steep = 0.0, steepOwnShare = 0.0;
if (SteepFill > 0.5) {
#if RAYHITGROUPSHADER || COMPUTESHADER
	float fieldUp = abs(n.z);  // a hit keeps the vertex normal
#else
	float fieldUp = wall.z;
#endif
	steep = T.steepSide(CliffFlat, CliffTiles, cell, saturate(local), fieldUp, Dist / 100.0);
}
// terrain.gd Detailed: painted relief from four neighbouring ground samples
// (perceptual brightness as height) on the surface gradient frame of the tile
// coordinate, then local contrast bounded by those neighbours.
float fade = 1.0 - smoothstep(25.0, 70.0, Dist / 100.0);
#if RAYHITGROUPSHADER || COMPUTESHADER
fade = 0.0;  // per ray, no relief taps or local contrast: they only ever reached the plain tile's colour
#endif
// gfx_terrain_surface (ei::surface::relief): the derived map's slope, sand
// and roughness where the colour is the authored tile's.
float4 surf = float4(0.0, 0.0, 1.0, 0.0);
float coverage = 0.0;
if (ReliefOn > 0.5 && fade > 0.0) {
	surf = T.surface(Relief, ReliefSampler, Info, cell, p, dx, dy);
	coverage = T.coverage(Tiles, rows, cell, p);
}
float sand = surf.a * coverage;
if (fade > 0.0) {
	float2 st = float2(1.0 / 512.0 * 8.0 * 1.5 / 0.75, 0.0);
	float4 unused;
	float4 l = T.ground(Atlas, AtlasSampler, Tiles, Info, rows, cell, local - st, dx, dy, unused);
	float4 r = T.ground(Atlas, AtlasSampler, Tiles, Info, rows, cell, local + st, dx, dy, unused);
	float4 d = T.ground(Atlas, AtlasSampler, Tiles, Info, rows, cell, local - st.yx, dx, dy, unused);
	float4 u = T.ground(Atlas, AtlasSampler, Tiles, Info, rows, cell, local + st.yx, dx, dy, unused);
	float3 luma = float3(0.2126, 0.7152, 0.0722);
	float2 slope = T.materialHeights ? float2(r.a - l.a, u.a - d.a) :
		float2(sqrt(max(dot(r.rgb, luma), 0.0)) - sqrt(max(dot(l.rgb, luma), 0.0)),
			sqrt(max(dot(u.rgb, luma), 0.0)) - sqrt(max(dot(d.rgb, luma), 0.0)));
	// The map's painted detail lacks the broad painted shading (TerrainSurfaceMaps.tuning.x 1.6).
	slope = lerp(slope, surf.xy * 1.6, coverage);
	float painted = lerp(lerp(lerp(lerp(1.1, 2.4, traits.x), 0.35, traits.y), 0.15, traits.w), 0.8, sand);
	// local rises along EI x, y (Unreal x, -y): its gradient on the vertex normal's
	// plane, not the triangle's.
	float3 gu = float3(1.0, 0.0, 0.0) - n * n.x, gv = float3(0.0, -1.0, 0.0) + n * n.y;
	float scale = rsqrt(max(max(dot(gu, gu), dot(gv, gv)), 1e-12));
	// The painted relief is the stretched picture's too: it goes with it.
	Nrm = normalize(n - (gu * slope.x + gv * slope.y) * scale * painted * fade * (1.0 - planes.y) * (1.0 - steep));
	float3 avg = (l.rgb + r.rgb + d.rgb + u.rgb) * 0.25;
	float3 lo = min(c, min(min(l.rgb, r.rgb), min(d.rgb, u.rgb))), hi = max(c, max(max(l.rgb, r.rgb), max(d.rgb, u.rgb)));
	c = clamp(c + (c - avg) * lerp(0.38, 0.16, traits.y) * fade, lo, hi);
	// Derived roughness: dry sand and soil stay matte; ice and smooth stone crests catch the light.
	if (ReliefOn > 0.5) {
		float base = lerp(lerp(lerp(lerp(0.94, 0.84, traits.x), 0.98, traits.y), 0.96, traits.z), 0.25, traits.w);
		// terrain_cliff_shader.gd: projected wall rock replaces the ground tile, so its derived roughness fades.
		float rough = lerp(base, clamp(base + (surf.z - base) * 2.0, 0.05, 1.0), coverage * (1.0 - planes.y));
		Surf = float4(sand, rough, 0.6 * (1.0 - smoothstep(0.5, 0.85, rough)) * fade, coverage);
	}
}
if (steep > 0.0) {
#if RAYHITGROUPSHADER || COMPUTESHADER
	float footprint = 0.0;
#else
	float footprint = max(length(gwx), length(gwy));
#endif
	float3 fill = T.steepMean(SteepMeans, cell, saturate(local)) * T.steepDetail(gw, footprint);
	steepOwnShare = SteepFill > 1.5 ? T.steepOwn(CliffTiles, cell, saturate(local)) : 0.0;
	if (steepOwnShare > 0.0) {
		// The side planes by the wall field's direction, as cliffWeights.
		float3 a = abs(wallNormal);
		float2 axes = a.xz * a.xz; axes /= max(axes.x + axes.y, 1e-8);
		axes = max(axes - 0.02, 0.0); axes /= max(axes.x + axes.y, 1e-8);
		fill = lerp(fill, T.steepAlbedo(Atlas, AtlasSampler, Info, CliffBlends, cell, saturate(local), gw, gwx, gwy,
			float3(axes.x, 1.0, axes.y)), steepOwnShare);
	}
	c = lerp(c, fill, steep);
}
// Projected wall rock replaces the ground tile on cliffs (cliff_albedo).
if (albedoPlanes.y > 0.0) {
	c = T.cliffAlbedo(Atlas, AtlasSampler, Info, CliffTiles, CliffBlends, c, cell, saturate(local), gw, gwx, gwy, albedoPlanes);
}
if (Debug > 1.5) {  // -EISteepDebug
	float up = max(abs(n.z), 0.05);
	// Red the projected pictures (the wall rock, and the fill's own picture), green the fill's tile mean.
	return float3(saturate(albedoPlanes.y + steep * steepOwnShare), steep * (1.0 - steepOwnShare),
		saturate(1.0 / up - 1.0) * (1.0 - albedoPlanes.y) * (1.0 - steep));
}
return c;
"""


# gfx_terrain Detailed (terrain.gd fragment; ei::surface): the macro brightness
# colour x mix(1, 0.92 + 0.16 macro, 1 - 0.6 soft) from the macro field at
# world x 0.012, and the detail noise relief: the DetailNormalNoise layers on
# the three planes at 0.45 / m (power-4 triplanar weights) plus the fine
# ground layer at 1.7 / m + 0.37 weighted mix(0.25, 0.85, grass), tangential
# only, with the relief mix(mix(mix(0.13, 0.10, stone), 0.055, soft), 0.025,
# ice) from the ground traits, faded out from 25 to 70 m. N is the painted
# relief normal. Damp banks: TerrainCells (per 1 m cell: liquid height or
# -10000, ground, liquid ground, material) darken by mix(0.20, 0.08, grass)
# within 0.02 .. 0.55 m of the surface. Returns the colour; Nrm.
TERRAIN_DETAIL_HLSL = """
float3 n = normalize(N);
float2 xy = P.xy / 100.0;
float stone = Traits.x, soft = Traits.y, grass = Traits.z, ice = Traits.w;
float macro = Texture2DSample(Macro, MacroSampler, xy * 0.012).a;
float3 c = Col * lerp(1.0, 0.92 + 0.16 * macro, 1.0 - soft * 0.6);
// CL-989. Soft contact follows actual roots, including the patches beyond
// the last traced chunk. Match both vegetation materials' fades. The short
// sunward lookup leaves the shaded lobe on the lee side of each tuft.
if (ContactView.z > 0.0) {
    float2 ground = float2(xy.x, -xy.y);
    float fd = distance(ground, ContactView.xy);
    float depth = distance(P, Eye) / 100.0;
    float blend = smoothstep(20.0, 36.0, fd);
    float3 weight = float3(1.0 - blend, blend, blend);
    weight.y *= 1.0 - smoothstep(80.0, 96.0, fd);
    weight.yz *= 1.0 - smoothstep(ContactFogStart, ContactView.w, depth);
    float2 sun = (ToSun.xy + ReliefSun.xy) * float2(1.0, -1.0);
    float2 uvContact = (ground + sun * lerp(0.10, 0.17, blend)) * ContactView.z;
    float3 roots = Texture2DSampleLevel(Contacts, ContactsSampler, uvContact, 0).rgb;
    c *= 1.0 - 0.38 * saturate(dot(roots, weight));
}
float fade = 1.0 - smoothstep(25.0, 70.0, Dist / 100.0);
float relief = lerp(lerp(lerp(0.13, 0.10, stone), 0.055, soft), 0.025, ice);
float3 w = pow(abs(n), 4.0);
w /= max(w.x + w.y + w.z, 1e-4);
float2 top = Texture2DSample(Detail, DetailSampler, xy * 0.45).xy * 2.0 - 1.0;
float2 fine = Texture2DSample(Detail, DetailSampler, xy * 1.7 + 0.37).xy * 2.0 - 1.0;
float2 sx = Texture2DSample(Detail, DetailSampler, float2(P.y, P.z) / 100.0 * 0.45).xy * 2.0 - 1.0;
float2 sy = Texture2DSample(Detail, DetailSampler, float2(P.x, P.z) / 100.0 * 0.45).xy * 2.0 - 1.0;
float sand = Surf.x;
top += fine * lerp(lerp(0.25, 0.85, grass), 0.6, sand);
float3 d = w.z * float3(top, 0.0) + w.x * float3(0.0, sx) + w.y * float3(sy.x, 0.0, sy.y);
// Ground noise shifts the 0.42 m ripple crests by a bounded amount. Rotating
// the projection in place instead makes its wavelength depend on how far
// the sand is from the map origin.
#if !RAYHITGROUPSHADER && !COMPUTESHADER
if (sand > 0.0) {
	float span = max(length(ddx(P)), length(ddy(P))) / 100.0;
	float rfade = 1.0 - smoothstep(0.25 * 0.45, 0.25, span);
	if (rfade > 0.0) {
		float2 warp = Texture2DSample(Detail, DetailSampler, xy * 0.031).xy * 2.0 - 1.0;
		float2 wind = float2(0.8, 0.6);
		float bend = 1.75 * dot(warp, float2(-wind.y, wind.x));
		float phase = dot(xy, wind) * (6.2831853 / 0.42) + bend + 3.0 * Texture2DSample(Macro, MacroSampler, xy * 0.09).a;
		float cyclesPerPixel = max(abs(ddx(phase)), abs(ddy(phase))) / 6.2831853;
		float primary = 1.0 - smoothstep(0.32, 0.5, cyclesPerPixel);
		float harmonic = 1.0 - smoothstep(0.16, 0.25, cyclesPerPixel);
		float dh = primary * cos(phase) + harmonic * 0.5 * cos(2.0 * phase);
		d += float3(-wind * dh * 0.62 * rfade, 0.0) * sand * w.z;
	}
}
#endif
d -= n * dot(n, d);
Nrm = normalize(n + d * lerp(relief, 0.09, sand) * fade);
// cliff_relief_normal (terrain_cliff_shader.gd), in Godot world space.
float3 gw = float3(P.x, P.z, P.y) / 100.0;
// The pixel's size on the wall field: a view ray's angle is continuous across
// triangles, where the world position's derivatives jump at each one.
float3 toEye = normalize(CamV);
float3 wallN = normalize(Smooth);
float footprint = max(length(ddx(toEye)), length(ddy(toEye))) * (Dist / 100.0) / max(abs(dot(wallN, toEye)), 0.15);
#if RAYHITGROUPSHADER || COMPUTESHADER
footprint = 1.0;  // no derivatives in ray hit groups: no cliff relief (as beyond 0.6 m a pixel)
#endif
float cfade = 1.0 - smoothstep(25.0, 70.0, Dist / 100.0);
if (Planes.y > 0.0 && cfade > 0.0 && footprint < 0.6) {
	struct EIRock {
		float hash(int2 c) {
			uint h = uint(c.x) * 73856093u ^ uint(c.y) * 19349663u;
			h ^= h >> 16u; h *= 0x7feb352du; h ^= h >> 15u; h *= 0x846ca68bu; h ^= h >> 16u;
			return float(h & 16777215u) / 16777215.0;
		}
		float3 noise(float2 p) {
			int2 c = int2(floor(p)); float2 f = frac(p), u = f * f * (3.0 - 2.0 * f), d = 6.0 * f * (1.0 - f);
			float a = hash(c), b = hash(c + int2(1, 0)), cc = hash(c + int2(0, 1)), e = hash(c + int2(1, 1));
			return float3(lerp(lerp(a, b, u.x), lerp(cc, e, u.x), u.y), lerp(b - a, e - cc, u.y) * d.x, lerp(cc - a, e - b, u.x) * d.y);
		}
		// Broad rounded ridges plus a finer layer, faded by the pixel footprint.
		float2 slope(float2 p, float fp) {
			float3 a = noise(p * 0.85 + float2(3.1, -7.9));
			float3 b = noise(p * 2.3 + float2(-12.7, 9.2));
			float ridge = (a.x - 0.5) / sqrt((a.x - 0.5) * (a.x - 0.5) + 0.02);
			return a.yz * (0.85 * ridge) * (1.0 - smoothstep(0.2, 0.6, fp)) + b.yz * 0.34 * (1.0 - smoothstep(0.06, 0.2, fp));
		}
	};
	EIRock R;
	float3 gn = Nrm.xzy, geometric = wallN.xzy, eye = toEye.xzy;
	float3 sl = 0;
	if (Planes.x > 0.0) { float2 q = R.slope(float2(-gw.z, gw.y), footprint); sl += float3(0.0, q.y, -q.x) * Planes.x; }
	if (Planes.z > 0.0) { float2 q = R.slope(gw.xy, footprint); sl += float3(q, 0.0) * Planes.z; }
	float3 pert = -(sl - gn * dot(gn, sl)) * cfade;
	pert *= min(1.0, 0.6 / max(length(pert), 1e-6));
	// ei::gfx::TracedReliefGround: the ridges are rock's. Under a summed sun, ground that is not stone keeps a share.
	pert *= lerp(ReliefGround, 1.0, stone);
	if (dot(geometric, gn) < 0.0) geometric = -geometric;
	float limit = 1.0, ga = -dot(pert, geometric), gb = -dot(pert, eye);
	if (ga > 0.0) limit = min(limit, 0.8 * max(dot(gn, geometric), 0.0) / ga);
	if (gb > 0.0) limit = min(limit, 0.8 * max(dot(gn, eye), 0.0) / gb);
	// ei::gfx::tracedReliefLimit: a ridge changes the wall's sun by at most ReliefSun.w of its n.L (0 under the
	// remake's clamped light, which hides them on its floor).
	if (ReliefSun.w > 0.0) {
		float3 sun = normalize(ReliefSun.xzy);
		float gs = abs(dot(pert, sun));
		if (gs > 0.0) limit = min(limit, ReliefSun.w * max(dot(gn, sun), 0.0) / gs);
	}
	float3 res = normalize(gn + pert * limit);
	if (dot(res, geometric) > 0.05 && dot(res, eye) > 0.0) Nrm = res.xzy;
}
// Damp banks follow the liquid layer; snow, ice and lava keep their own look.
int2 ci = int2(floor(float2(P.x, -P.y) / 100.0));
if (CellSize.x > 0.5 && all(ci >= 0) && ci.x < int(CellSize.x) && ci.y < int(CellSize.y)) {
	float4 cell = Cells.Load(int3(ci, 0));
	int g = int(cell.g + 0.5);
	float wet = 1.0 - smoothstep(0.02, 0.55, abs(P.z / 100.0 - cell.r));
	if (int(cell.b + 0.5) == 13 || g == 9 || g == 10 || g == 12) wet = 0.0;
	c *= 1.0 - wet * lerp(0.20, 0.08, grass);
}
return c;
"""


# gfx_caustics (water_caustics.gd, ei::water): the bed mask per 2 x 2 m tile
# (lowest surface, material, highest surface, valid; read exactly) gives the
# amount smoothstep(0.04, 0.25, depth) x exp(-0.45 x the height under the
# highest surface), bilinear between the four tiles; two layers of the
# cellular pattern (plane x 0.13 and rotated x 0.17, scrolling s / 61, s / 83,
# -s / 97, s / 53) brighten the bed by 0.65 x min(a + b, 1) x amount x the
# sun's strength, on level ground (normal z 0.6 .. 0.85) within 35 .. 65 m.
# terrain.gd _underwater / gfx.gd ei_vertex_colours (ei::water::bedLight):
# land under a liquid of alpha a, depth m below its surface, loses its light
# by k = depth^2 / (15 (1 - a)) (TerrainCells: the liquid height in R, the
# material's 1 / (15 (1 - a)) in A). The engine lights the albedo once, so
# it takes the sun's factor max(0, 1 - Lz^2 k) (SunUp2: Lz^2).
TERRAIN_BED_HLSL = """
SpecOut = Spec;
int2 ci = int2(floor(float2(P.x, -P.y) / 100.0));
if (CellSize.x < 0.5 || any(ci < 0) || ci.x >= int(CellSize.x) || ci.y >= int(CellSize.y)) {
	return Col;
}
float4 cell = Cells.Load(int3(ci, 0));
float depth = cell.r - P.z / 100.0;
if (cell.a <= 0.0 || depth <= 0.0) {
	return Col;
}
// scene_raytrace_shader.gd CAPTURE: (albedo x light + specular) x max(1 - k, 0): the bed's highlight goes too.
float bed = max(0.0, 1.0 - SunUp2 * depth * depth * cell.a);
SpecOut = Spec * bed;
return Col * bed;
"""


TERRAIN_CAUSTIC_HLSL = """
float ex = P.x / 100.0, ey = -P.y / 100.0, ez = P.z / 100.0;
float gx = ex * 0.5 - 0.5, gy = ey * 0.5 - 0.5;
int cx = (int)floor(gx), cy = (int)floor(gy);
float qx = gx - cx, qy = gy - cy;
float am[4];
for (int k = 0; k < 4; ++k) {
	int x = cx + (k & 1), y = cy + (k >> 1);
	am[k] = 0.0;
	if (x >= 0 && y >= 0 && x < (int)Size.x && y < (int)Size.y) {
		float4 v = Bed.Load(int3(x, y, 0));
		am[k] = v.w * smoothstep(0.04, 0.25, v.x - ez) * exp(-max(v.z - ez, 0.0) * 0.45);
	}
}
float bed = lerp(lerp(am[0], am[1], qx), lerp(am[2], am[3], qx), qy);
float fade = 1.0 - smoothstep(35.0, 65.0, Dist / 100.0);
float amount = bed * smoothstep(0.6, 0.85, normalize(N).z) * Sun * fade;
if (amount <= 0.0) {
	return Col;
}
float2 q = float2(ex, -ey);
float2 uva = q * 0.13 + float2(frac(T / 61.0), frac(T / 83.0));
float2 uvb = float2(0.8 * q.x + 0.6 * q.y, -0.6 * q.x + 0.8 * q.y) * 0.17 + float2(frac(-T / 97.0), frac(T / 53.0));
float a = Texture2DSample(Pattern, PatternSampler, uva).r;
float b = Texture2DSample(Pattern, PatternSampler, uvb).r;
return Col * (1.0 + 0.65 * min(a + b, 1.0) * amount);
"""


# gfx_soft_ground (ground_surface_shader.gd soft_height, TERRAIN_SHADER): the
# snow track texture (r depression, g bank, b stamp time, a compression) over
# its 64 m window; height = (g (1 - smoothstep(0.05, 0.30, r)) - r) x a,
# faded (240 - age) / 60; compacted texels darken by 0.16 r and the track's
# height gradient tilts the normal (the remake displaces subdivided
# vertices; this mesh is not tessellated). Returns the colour; Nrm.
TERRAIN_SNOW_HLSL = """
Nrm = N;
Factor = float3(1.0, 1.0, 1.0);
float2 e = float2(P.x / 100.0, -P.y / 100.0);
float2 uv = (e - Origin.xy) / max(Origin.z, 1.0);
if (Origin.z < 1.0 || any(uv < 0.0) || any(uv > 1.0)) {
	return Col;
}
float texel = 1.0 / 1024.0;
float4 t = Track.SampleLevel(TrackSampler, uv, 0);
if (t.w <= 0.0) {
	return Col;
}
float fade = saturate((240.0 - max(Now - t.z, 0.0)) / 60.0);
float r = t.x * fade;
#define EI_SOFT(s) ((s.y * (1.0 - smoothstep(0.05, 0.30, s.x)) - s.x) * s.w * saturate((240.0 - max(Now - s.z, 0.0)) / 60.0))
float4 tx0 = Track.SampleLevel(TrackSampler, uv - float2(texel, 0), 0), tx1 = Track.SampleLevel(TrackSampler, uv + float2(texel, 0), 0);
float4 ty0 = Track.SampleLevel(TrackSampler, uv - float2(0, texel), 0), ty1 = Track.SampleLevel(TrackSampler, uv + float2(0, texel), 0);
float step = Origin.z / 1024.0;
float dx = (EI_SOFT(tx1) - EI_SOFT(tx0)) / (2.0 * step), dy = (EI_SOFT(ty1) - EI_SOFT(ty0)) / (2.0 * step);
Nrm = normalize(N + float3(-dx, dy, 0.0));
// arena_winter_terrain.gd: at the spectator distance a stronger tint, 0.28 for 0.16.
float tint = 1.0 - r * lerp(0.16, 0.28, saturate(On));
if (On <= 0.5) {
	return Col * tint;
}
// terrain.gd shades a track after the winter colour, so the arena hands the factor on (ARENA_WINTER_HLSL).
Factor = float3(tint, tint, tint);
return Col;
"""


# ei::gfx::arenaLight on the land. light_code per pixel: lin(max(ambient, sun x n.l)) is steep where the engine's sum
# of sky and sun is flat (0.44 to 0.75 against 0.44 to 0.52 from level snow to a wall facing the sun); that step is
# what makes a bank or a rock stand out. The ratio is 1 on level ground. Back faces keep the shadow's factor, the land
# being in the sun's map. A sunward slope asks for more than the base colour's 1: the rest is emission.
LAND_RASTER_HLSL = """
Over = float3(0.0, 0.0, 0.0);
// The quest lights' additive colour on this pixel: the table's rows after the LandLampRows lamp rows.
float3 questPeak = float3(0.0, 0.0, 0.0);
// Only the primary terrain surface receives the original quest highlight.
// A secondary ray hitting the ground must not light the nearby wagon or tent.
#if FEATURE_LEVEL >= FEATURE_LEVEL_SM5 && PIXELSHADER && !RAYHITGROUPSHADER
if (QuestRadiance > 0.0) {
	float3 peak = 0.0;
	for (int row = int(LandLampRows); row < int(VillageLightCount); ++row) {
		float4 source = VillageLightTable.Load(int3(0, row, 0));
		float3 delta = source.xyz - W;
		float d2 = dot(delta, delta);
		float attenuation = saturate(1.0 - d2 / max(source.w * source.w, 1.0));
		float facing = saturate(1.0 + dot(normalize(G), delta * rsqrt(max(d2, 0.01))));
		peak = max(peak, VillageLightTable.Load(int3(1, row, 0)).rgb * attenuation * facing);
	}
	// Fixed-function specular adds in stored colour space after the terrain texture (and the marks drawn on it).
	float3 linearTile = saturate(Col * Mark.a + Mark.rgb);
	float3 tile = select(linearTile <= 0.0031308, linearTile * 12.92, 1.055 * pow(linearTile, 1.0 / 2.4) - 0.055);
	float3 marked = saturate(tile + peak);
	float3 linearMarked = select(marked <= 0.04045, marked / 12.92, pow((marked + 0.055) / 1.055, 2.4));
	Over = max(linearMarked - linearTile, 0.0) * QuestRadiance;
	questPeak = peak;
}
#endif
if (ToSun.w <= 0.0) {
	return Col;
}
#define EI_LIN(v) select(v <= 0.04045, v / 12.92, pow((v + 0.055) / 1.055, 2.4))
float x = saturate(dot(normalize(N), ToSun.xyz));
// Without the terrain field (e.g. arena boards), use the surface normal, never the painted relief.
float facing = smoothstep(0.0, 0.12, dot(normalize(G), ToSun.xyz));
float visibility = 1.0;
#if FEATURE_LEVEL > FEATURE_LEVEL_ES3_1
// GH-204: a low sun crosses the authored vertex normals several times on one slope. The old
// facing threshold drew a separate dark wedge on every triangle, even on a fully lit hillside.
// Match the light function's bilinear terrain visibility, as gfx.gd uses terrain ATTENUATION.
if (LandSunSize.x > 0.5) {
	float2 grid = float2(W.x - LandSunSize.z, LandSunSize.w - W.y) / 100.0;
	visibility = LandSun.SampleLevel(LandSunSampler, (grid + 0.5) / LandSunSize.xy, 0.0).r;
	facing = visibility;
}
#endif
float3 d0 = min(max(Amb.rgb, SunC.rgb * ToSun.w), 1.0), dk = d0 * Amb.a;
// gfx.gd ei_vertex_colours: local lights are in the same max(), with the land's wrap (f 1 on a face turned to
// the light), and the sun's shadow halves the result. An engine light adds on top instead: a pool that filled in the
// shadows round the hero at dusk and stood the wrong colour on a shaded slope.
struct EILandLocalLight {
	float3 contribution(float4 at, float3 colour, float3 p, float3 normal) {
		if (at.w <= 0.0) return 0.0;
		float3 lv = at.xyz - p;
		float a = 1.0 - dot(lv, lv) / (at.w * at.w);
		if (a <= 0.0) return 0.0;
		float k = dot(normal, normalize(lv));
		return colour * a * (k > 0.0 ? 1.0 : max(k + 1.0, 0.0));
	}
};
EILandLocalLight localLight;
float3 lamp = float3(0.0, 0.0, 0.0);
float3 surfaceNormal = normalize(N);
#if FEATURE_LEVEL >= FEATURE_LEVEL_SM5
[branch] if (LandLampRows > 0.0) {
	[loop] for (int row = 0; row < int(LandLampRows); ++row) {
		float4 at = VillageLightTable.Load(int3(0, row, 0));
		float3 colour = VillageLightTable.Load(int3(1, row, 0)).rgb;
		lamp = max(lamp, localLight.contribution(at, colour, W, surfaceNormal));
	}
} else
#endif
{
	float4 passAt[4] = {L0, L1, L2, L3};
	float4 passC[4] = {C0, C1, C2, C3};
	for (int i = 0; i < 4; ++i) {
		lamp = max(lamp, localLight.contribution(passAt[i], passC[i].rgb, W, surfaceNormal));
	}
}
float3 dsun = min(max(Amb.rgb, SunC.rgb * x), 1.0);
float3 dx = min(max(dsun, lamp), 1.0) * lerp(Amb.a, 1.0, facing);
#define EI_SRGB(v) select(v <= 0.0031308, v * 12.92, 1.055 * pow(v, 1.0 / 2.4) - 0.055)
// gfx.gd light_code ei_draw_colour / ei_draw_factor: D3D modulates the stored sRGB texel by the light, and the
// display value is decoded once, lin(srgb(albedo) x d). Decoding the albedo and the light apart, albedo x lin(d),
// agrees only where d reaches 1 (a sunward slope at noon) and darkens the ground as the sun sinks: a quarter
// under the remake at 21 h in LiA's first camp, its blue most (CL-265).
float3 albedo = EI_SRGB(saturate(Col));
float3 g0 = EI_LIN(d0), sky = EI_LIN(dk);
// The engine already attenuates the direct sun by this field. Include that in the response
// we divide out, so the sRGB half-tone is applied once.
float3 engine = sky * (1.0 + SkyOver) + (g0 - sky) / ToSun.w * x * visibility;
float3 lit = EI_LIN(albedo * dx) / max(engine, 0.001);
// The base colour stops at 1 and the rest is emission, which no shadow reaches: all of it for the sun's own response,
// which the engine's shadow would have stopped anyway only at a slope; a part for a pool, or bright ground in the
// shade of a pool glows green. Godot halves it there.
float3 sunLit = EI_LIN(albedo * dsun * lerp(Amb.a, 1.0, facing)) / max(engine, 0.001);
// GitHub #293: the ground marks (blood, footprints, scorches) are decals the engine draws into the base colour after
// this node (DBuffer A: Mark.rgb the mark's colour x its cover, Mark.a one minus the cover). The emission comes from
// the marked texel, as the original lights the mark with the ground: from the bare sand the hero's night pool
// stood yellow where the blood lay. The base colour stays the bare ground's, which the engine marks itself.
// At night (HALO_SHADER's night: the sun's mean colour under 0.45 to 0.78; the moon is the sun then, above the ambient)
// the base colour keeps the ground as the night lights it and the pool's whole addition is emission. Below 1 in the
// base the engine's blue moon multiplied the pool per channel: in the moon's shadow the blue went and a warm pool
// stood olive on dark paving, and at 0.25 of its rest the pool on snow stood half the remake's (GitHub #169).
float night = 1.0 - smoothstep(0.45, 0.78, (SunC.r + SunC.g + SunC.b) / 3.0);
float3 base = lerp(lit, min(lit, sunLit), night);
float3 markedAlbedo = EI_SRGB(saturate(Col * Mark.a + Mark.rgb));
lit = EI_LIN(markedAlbedo * dx) / max(engine, 0.001);
sunLit = EI_LIN(markedAlbedo * dsun * lerp(Amb.a, 1.0, facing)) / max(engine, 0.001);
float3 poolOver = max(lit - max(sunLit, 1.0), 0.0);
// With no sun to speak of no shadow would halve it: the lamps' pool at night keeps all its light.
float sunOverAmbient = max(SunC.r, max(SunC.g, SunC.b)) * ToSun.w / max(max(Amb.r, max(Amb.g, Amb.b)), 0.01);
Over = (max(min(lit, sunLit) - 1.0, 0.0) + poolOver * lerp(1.0, PoolOver, smoothstep(0.45, 0.75, sunOverAmbient))) * engine * Radiance;
float3 ground = min(lit, sunLit);
Over = lerp(Over, (max(ground - 1.0, 0.0) + lit - ground) * engine * Radiance, night);
// GitHub #293: the quest light's fixed-function specular on the raster land too, added in stored colour space to the
// lit tile, srgb(albedo) x d + s (gfx.gd ei_draw_colour); the display-linear difference is emission like the pools'.
float3 shown = saturate(markedAlbedo * dx);
Over += max(EI_LIN(saturate(shown + questPeak)) - EI_LIN(shown), 0.0) * Radiance;
return base;
"""


# arena_winter_terrain.gd WINTER_COLOR, with the track's shading on top of it (terrain.gd's order).
ARENA_WINTER_HLSL = """
if (On <= 0.0) {
	return Col;
}
float n = Texture2DSample(Macro, MacroSampler, P.xy / 100.0 * 0.035).r;
float3 c = lerp(float3(0.83, 0.89, 0.95), Col * float3(0.88, 0.94, 1.0), 0.20) * (0.94 + 0.10 * n) * Factor;
return lerp(Col, c, saturate(On));
"""


def terrain(weather):
    m = fresh_material("M_EITerrain")
    tex = texture_sample(m, -900, 0)
    m.set_editor_property("tangent_space_normal", False)
    normal_ws = MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -900, 300)
    position = MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -900, 500)
    terrain_origin = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 450)
    terrain_origin.set_editor_property("parameter_name", "TerrainOrigin")
    terrain_origin.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    local_position = MEL.create_material_expression(m, unreal.MaterialExpressionSubtract, -1100, 450)
    MEL.connect_material_expressions(position, "", local_position, "A")
    MEL.connect_material_expressions(terrain_origin, "RGB", local_position, "B")
    macro = noise_texture(m, "Macro", -900, 600)
    def texture_object(name, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1300, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
        return node

    def scalar(name, value, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node

    tile_id = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 1800)
    tile_id.set_editor_property("coordinate_index", 1)
    tsize = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 2300)
    tsize.set_editor_property("parameter_name", "TransitionSize")
    tsize.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    transition = custom_node(m, TERRAIN_GROUND_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (tex, "RGB"), "P": (local_position, ""),
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 1900), ""),
        "TileId": (tile_id, ""),
        "Atlas": (texture_object("Atlas", 2000), ""), "AtlasCount": (scalar("AtlasCount", 1.0, 2100), ""),
        "Tiles": (texture_object("TransitionTiles", 2200), ""), "Info": (texture_object("TerrainTiles", 2400), ""),
        "Size": (tsize, "RGBA"), "Debug": (scalar("TransitionDebug", 0.0, 2500), ""), "N": (normal_ws, ""),
        "TerrainDetail": (scalar("TerrainDetail", 1.0, 2530), ""),
        "CliffTiles": (texture_object("CliffTiles", 3000), ""), "CliffFlat": (texture_object("CliffFlatness", 3100), ""),
        "CliffBlends": (texture_object("CliffBlends", 3200), ""), "CliffOn": (scalar("CliffOn", 0.0, 3300), ""),
        "SteepMeans": (texture_object("SteepMeans", 3350), ""), "SteepFill": (scalar("SteepFill", 0.0, 3380), ""),
        "Relief": (texture_object("Relief", 3400), ""), "ReliefOn": (scalar("ReliefOn", 0.0, 3500), ""),
        "WallNormal": (scalar("WallNormal", 1.0, 3550), ""),
        "Dist": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -1300, 2600), "")},
        -1000, 0, "EI ground (tiles, transitions, painted relief)",
        (("Nrm", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("Traits", unreal.CustomMaterialOutputType.CMOT_FLOAT4),
         ("Planes", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("Surf", unreal.CustomMaterialOutputType.CMOT_FLOAT4),
         ("Smooth", unreal.CustomMaterialOutputType.CMOT_FLOAT3)))
    cells = texture_object("TerrainCells", 2700)
    cell_size = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 2800)
    cell_size.set_editor_property("parameter_name", "TerrainCellSize")
    cell_size.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    contacts = texture_object("GrassContact", 6450)
    contacts.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    detail = custom_node(m, TERRAIN_DETAIL_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (transition, ""), "N": (transition, "Nrm"), "Traits": (transition, "Traits"), "P": (local_position, ""), "Macro": (macro, ""),
        "Planes": (transition, "Planes"), "Smooth": (transition, "Smooth"), "CamV": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -900, 900), ""),
        "Cells": (cells, ""), "CellSize": (cell_size, ""), "Surf": (transition, "Surf"),
        "Detail": (noise_texture(m, "Detail", -900, 700), ""),
        "Contacts": (contacts, ""), "ContactView": (vector_param(m, "GrassContactView", -1300, 6550), "RGBA"),
        "ContactFogStart": (scalar("GrassContactFogStart", 0.0, 6650), ""),
        "ToSun": (vector_param(m, "ArenaToSun", -1300, 6750), "RGBA"),
        "Eye": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -1300, 6850), ""),
        "ReliefSun": (vector_param(m, "CliffReliefSun", -900, 1000), "RGBA"), "ReliefGround": (scalar("CliffReliefGround", 1.0, 1100), ""),
        "Dist": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -900, 800), "")},
        -600, 0, "EI ground detail", (("Nrm", unreal.CustomMaterialOutputType.CMOT_FLOAT3),))
    track = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -900, 1500)
    track.set_editor_property("parameter_name", "SnowTrack")
    track.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    origin = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -900, 1600)
    origin.set_editor_property("parameter_name", "SnowTrackOrigin")
    origin.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    now = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -900, 1700)
    now.set_editor_property("parameter_name", "SnowTrackNow")
    now.set_editor_property("default_value", 0.0)
    snow = custom_node(m, TERRAIN_SNOW_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (mobile_pick(m, detail, "", transition, "", -450, 1300), ""), "N": (mobile_pick(m, detail, "Nrm", transition, "Nrm", -450, 1400), ""),
        "P": (position, ""), "Track": (track, ""),
        "Origin": (origin, ""), "Now": (now, ""), "On": (scalar("ArenaWinter", 0.0, 4400), "")}, -450, 0, "EI snow tracks",
        (("Nrm", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("Factor", unreal.CustomMaterialOutputType.CMOT_FLOAT3)))
    # On phones the land's normal is the vertex normal (world space: tangent_space_normal is off).
    mobile_normal = MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, 300, 1500)
    MEL.connect_material_property(mobile_pick(m, snow, "Nrm", mobile_normal, "", 450, 1500), "", unreal.MaterialProperty.MP_NORMAL)
    winter_color = custom_node(m, ARENA_WINTER_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (snow, ""), "P": (local_position, ""), "Macro": (macro, ""), "On": (scalar("ArenaWinter", 0.0, 4400), ""),
        "Factor": (snow, "Factor")}, -400, 350, "EI arena winter powder")
    wet = custom_node(m, TERRAIN_WET_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (winter_color, ""),
        "N": (normal_ws, ""),
        "Wet": (collection_param(m, weather, "Wetness", -600, 400), ""),
        "Traits": (transition, "Traits"), "Cells": (cells, ""), "CellSize": (cell_size, ""), "Surf": (transition, "Surf"),
        "Cover": (texture_object("RainCover", 2900), ""), "P": (local_position, ""),
        "PuddleOn": (scalar("PuddleOn", 1.0, 2950), ""), "DrySpec": (scalar("DrySpecular", 0.1, 2960), ""),
        "Macro": (macro, "")}, -300, 0, "EI wet ground", ("Rough", "Spec"))
    bed = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -600, 900)
    bed.set_editor_property("parameter_name", "CausticBed")
    bed.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    size = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -600, 1000)
    size.set_editor_property("parameter_name", "CausticBedSize")
    size.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    sun = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -600, 1100)
    sun.set_editor_property("parameter_name", "CausticSun")
    sun.set_editor_property("default_value", 0.0)
    caustic = custom_node(m, TERRAIN_CAUSTIC_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (wet, ""), "P": (local_position, ""), "N": (normal_ws, ""), "Bed": (bed, ""), "Size": (size, ""),
        "Pattern": (noise_texture(m, "CausticPattern", -600, 1200), ""), "Sun": (sun, ""),
        "Dist": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -600, 1300), ""),
        "T": (MEL.create_material_expression(m, unreal.MaterialExpressionTime, -600, 1400), "")}, -100, 0, "EI caustics")
    sun_up = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -100, 1500)
    sun_up.set_editor_property("parameter_name", "BedSunUp2")
    sun_up.set_editor_property("default_value", 0.75)
    bed_light = custom_node(m, TERRAIN_BED_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (caustic, ""), "P": (local_position, ""), "Cells": (cells, ""), "CellSize": (cell_size, ""),
        "SunUp2": (sun_up, ""), "Spec": (wet, "Spec")}, 50, 0, "EI bed under liquids", ("SpecOut",))
    land_sun = texture_object("LandSun", 6200)
    land_sun.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    land_raster = custom_node(m, LAND_RASTER_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "LandSun": (land_sun, ""), "LandSunSize": (vector_param(m, "LandSunSize", -1300, 6300), "RGBA"),
        "Col": (mobile_pick(m, bed_light, "", tex, "RGB", -150, 4300), ""), "N": (mobile_pick(m, snow, "Nrm", normal_ws, "", -150, 4400), ""), "G": (normal_ws, ""), "ToSun": (vector_param(m, "ArenaToSun", -1300, 4500), "RGBA"),
        "SunC": (vector_param(m, "ArenaSunLight", -1300, 4600), "RGBA"), "Amb": (vector_param(m, "ArenaAmbientLight", -1300, 4700), "RGBA"),
        "SkyOver": (scalar("LandSkyOver", 0.0, 4900), ""), "Radiance": (scalar("ArenaRadiance", 0.0, 4800), ""),
        "W": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 5000), ""),
        "PoolOver": (scalar("LandPoolOver", 0.25, 5050), ""), "QuestRadiance": (scalar("QuestRadiance", 0.0, 5070), ""),
        "L0": (vector_param(m, "LandLight0", -1300, 5100), "RGBA"), "L1": (vector_param(m, "LandLight1", -1300, 5200), "RGBA"),
        "L2": (vector_param(m, "LandLight2", -1300, 5300), "RGBA"), "L3": (vector_param(m, "LandLight3", -1300, 5400), "RGBA"),
        "C0": (vector_param(m, "LandLightC0", -1300, 5500), "RGBA"), "C1": (vector_param(m, "LandLightC1", -1300, 5600), "RGBA"),
        "C2": (vector_param(m, "LandLightC2", -1300, 5700), "RGBA"), "C3": (vector_param(m, "LandLightC3", -1300, 5800), "RGBA"),
        "VillageLightTable": (texture_object("VillageLightTable", 5900), ""), "VillageLightCount": (scalar("VillageLightCount", 0.0, 6000), ""),
        "LandLampRows": (scalar("LandLampRows", 0.0, 6050), ""), "Mark": (land_marks(m, -1300, 6100), "")},
        120, 0, "EI land raster light",
        (("Over", unreal.CustomMaterialOutputType.CMOT_FLOAT3),))
    # Phones (records/android-rp5-2026-11-08.md): the plain tile colour lit by the engine, no emission, matte. The
    # raster light model, wetness, puddles and the bed light cost per pixel what a 60 Hz phone frame cannot pay.
    MEL.connect_material_property(land_raster, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(land_raster, "Over", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(mobile_constant(m, wet, "Rough", 1.0, 300, 1900), "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(mobile_constant(m, bed_light, "SpecOut", 0.0, 300, 2000), "", unreal.MaterialProperty.MP_SPECULAR)
    if GROUND_RVT:
        # gfx_ground_contact: the land's final colour, normal and surface.
        out = MEL.create_material_expression(m, unreal.MaterialExpressionRuntimeVirtualTextureOutput, 200, 1000)
        MEL.connect_material_expressions(bed_light, "", out, "BaseColor")
        MEL.connect_material_expressions(snow, "Nrm", out, "Normal")
        MEL.connect_material_expressions(wet, "Rough", out, "Roughness")
        MEL.connect_material_expressions(wet, "Spec", out, "Specular")
    # biome_mounds.gd VERTEX: the pile meshes (MI_EITerrainMound's static
    # switch) carry their baked rise in UV2.x and sink it from 24 to 32 m
    # from the focus; the land's own permutation has no offset.
    mound_focus = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1600, 3400)
    mound_focus.set_editor_property("parameter_name", "Focus")
    mound_uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1600, 3500)
    mound_uv.set_editor_property("coordinate_index", 2)
    sink = custom_node(m, MOUND_WPO_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1600, 3600), ""),
        "Focus": (mound_focus, "RGB"), "Rise": (mound_uv, ""), "Track": (track, ""), "Origin": (origin, ""), "Now": (now, "")},
        -1100, 3450, "EI mound fade")
    switch = MEL.create_material_expression(m, unreal.MaterialExpressionStaticSwitchParameter, -800, 3450)
    switch.set_editor_property("parameter_name", "Mound")
    switch.set_editor_property("default_value", False)
    MEL.connect_material_expressions(sink, "", switch, "True")
    land_uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1600, 3800)
    land_uv.set_editor_property("coordinate_index", 2)
    tile_uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1600, 4000)
    tile_uv.set_editor_property("coordinate_index", 1)
    soft_tiles = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1600, 4100)
    soft_tiles.set_editor_property("parameter_name", "SoftTiles")
    soft_tiles.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    soft_size = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1600, 4200)
    soft_size.set_editor_property("parameter_name", "SoftTileSize")
    soft_size.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    press = custom_node(m, LAND_TRACK_WPO_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1600, 3900), ""),
        "Mask": (land_uv, ""), "Track": (track, ""), "Origin": (origin, ""), "Now": (now, ""),
        "Tile": (tile_uv, ""), "Tiles": (soft_tiles, ""), "Size": (soft_size, "")},
        -1100, 3700, "EI soft ground tracks")
    MEL.connect_material_expressions(press, "", switch, "False")
    MEL.connect_material_property(switch, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    return m


def terrain_mound():
    # The land material with the Mound switch on (biome_mounds.gd).
    path = f"{FOLDER}/MI_EITerrainMound"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    mi = TOOLS.create_asset("MI_EITerrainMound", FOLDER, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    MEL.set_material_instance_parent(mi, unreal.load_asset(f"{FOLDER}/M_EITerrain"))
    MEL.set_material_instance_static_switch_parameter_value(mi, "Mound", True)
    MEL.update_material_instance(mi)
    ASSETS.save_loaded_asset(mi)
    unreal.log(f"EI_ASSETS created {mi.get_path_name()}")
    return mi


def cloud_material():
    # The daylight subsystem loads the cloud at runtime. A reference under
    # /Game/EI lets the cooker follow just this material and its textures.
    path = f"{FOLDER}/MI_EICloud"
    parent = unreal.load_asset("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst")
    if not parent:
        raise RuntimeError("Cannot build MI_EICloud without the engine cloud material")
    mi = ASSETS.load_asset(path) if ASSETS.does_asset_exist(path) else TOOLS.create_asset(
        "MI_EICloud", FOLDER, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    MEL.set_material_instance_parent(mi, parent)
    MEL.update_material_instance(mi)
    ASSETS.save_loaded_asset(mi)


# The original water vertex waves (terrain.gd WATER_SHADER, ei/water_waves.gd)
# as a world position offset in centimetres. W: the vertex's wave and phase
# grid value (UV1); the map's wave clock comes as parameters. EI is Unreal's
# (x, -y) in metres. Returns the offset; Spec gets the specular byte colour.
WAVE_HLSL = """
float2 ei = float2(P.x, -P.y) / 100.0;
float2 cr = ei + 0.5;
cr = floor(cr) - 32.0 * floor(floor(cr) / 32.0);
float wave = W.x * Enable;
const float TAU = 6.2831854820251465;
#define EI_SINE(x) sin(float(int(round((x) * 81.48733086305042)) & 511) * 0.012271846303085)
float travelling = fmod(TAU + dot(ei, Grad), TAU);
float temporal = fmod(Phase * wave, TAU);
float s = EI_SINE(travelling + temporal + fmod(W.y, 16.0));  // + 16 swamp, + 32 lava
float a = Amplitude * wave;
float t2 = 0.05 * Ticks;
float3 d = float3(EI_SINE(cr.x * 0.7853981 + t2) * a * 3.0, EI_SINE(cr.y * 0.7853981 + t2) * a * 3.0, s * a * 0.25);
Spec = s >= 0.0 ? fmod(round(s * (Force * wave * 50.0 * Rgb)), 256.0) / 255.0 : float3(0, 0, 0);
return float3(d.x, -d.y, d.z) * 100.0;
"""


# CL-997. Evaluate the same wave profile on the one-metre mesh and at the
# shading point. Return (slope XY, elevation in metres, breaking crest).
# Use undisplaced coordinates throughout so the foam stays on the crest.
WATER_SWELL_HLSL = """
float kind = floor(W.y / 16.0 + 0.001);
float2 q = Rest.xy * 0.01;
float t = Ticks * 0.055;
if (Enable < 0.5 || Fx < 0.5) return 0;
if (kind > 2.5) {
	// Superpose two deep-water swells (omega^2 = g k) and shoal into
	// shorter, steeper fronts parallel to the local shore. Positive
	// distance points out to sea, so +time brings these crests inland.
	float d = Coast.x;
	float nearBank = 1.0 - smoothstep(5.0, 15.0, d);
	float wet = smoothstep(-0.2, 0.65, Bed.x);
	float wind = 0.6 + 0.95 * saturate(Force);
	float2 k1 = float2(0.61, -0.23), k2 = float2(0.48, 0.89);
	float a = dot(q, k1) - 2.53 * t + 0.67 * sin(dot(q, float2(0.18, 0.39)) - 0.46 * t);
	float b = dot(q, k2) - 3.15 * t + 0.58 * sin(dot(q, float2(-0.49, 0.21)) + 0.38 * t);
	float2 wide = float2(0.145, 0.064) * wind;
	float height = dot(wide, sin(float2(a, b)));
	float2 slope = k1 * (wide.x * cos(a)) + k2 * (wide.y * cos(b));
	float2 across = float2(0.34, 0.29);
	float bend = dot(q, across) - 0.52 * t;
	float roll = 0.99 * d + 2.46 * t + 0.65 * sin(bend) + 0.29 * sin(b);
	float2 grad = 0.99 * Coast.yz + 0.65 * cos(bend) * across + 0.29 * cos(b) * k2;
	float s = sin(roll), c = cos(roll);
	float group = 0.83 + 0.17 * sin(dot(q, float2(-0.23, 0.18)) - t * 0.83);
	float amp = 0.205 * wind * group;
	// Second harmonic sharpens the crest and broadens the trough.
	float rise = amp * (s + 0.36 * (s * s - 0.5));
	float2 face = amp * c * (1.0 + 0.72 * s) * grad;
	height = lerp(height, rise + 0.032 * sin(b), nearBank);
	slope = lerp(slope, face + 0.032 * cos(b) * k2, nearBank);
	float breaker = (1.0 - smoothstep(0.86, 2.35, Bed.x)) * nearBank;
	// Leave aerated water just behind the advancing lip.
	float lip = smoothstep(0.73, 0.995, s);
	float wash = smoothstep(0.0, 1.0, 0.65 * s - 0.76 * c);
	return float4(slope * wet, height * wet, breaker * group * (lip + 0.52 * wash));
}
float speed = length(Current.xy);
float run = smoothstep(0.015, 0.08, speed);
if (kind != 0.0 || run <= 0.0) return 0;
// Cross-fade two advected wave packets. Projecting the position onto a
// changing flow direction would tear the fronts apart around bends.
float2 dir = float2(Current.x, -Current.y) / max(speed, 0.00001);
float velocity = min(0.5 + 2.5 * speed, 4.0);
float2 travel = dir * (velocity * 2.2 / max(1.0, Current.z * velocity * 2.2 / speed));
float2 phase = frac(t / 2.2 + float2(0.0, 0.5));
float blend = smoothstep(0.0, 1.0, abs(1.0 - 2.0 * phase.x));
float2 qa = q - travel * (phase.x - 0.5);
float2 qb = q - travel * (phase.y - 0.5) + float2(5.2, 3.7);
// Bend and stagger the short crests with transported noise. Explicit LOD
// keeps the mesh and pixel evaluations in phase.
float2 eddy = float2(Noise.SampleLevel(NoiseSampler, qa * 0.078, 0).a,
                     Noise.SampleLevel(NoiseSampler, qb * 0.078, 0).a) - 0.5;
qa += float2(1.7, -1.25) * eddy.x;
qb += float2(-1.3, 1.6) * eddy.y;
float2 k1 = float2(1.52, 0.51), k2 = float2(-0.37, 1.87), k3 = float2(1.74, -1.51);
float3 weights = abs(float3(dot(k1, dir), dot(k2, dir), dot(k3, dir))) * float3(0.46, 0.36, 0.18);
float3 a = float3(dot(k1, qa), dot(k2, qa), dot(k3, qa));
float3 b = float3(dot(k1, qb), dot(k2, qb), dot(k3, qb));
float crest = dot(weights, lerp(sin(a), sin(b), blend));
float3 slope = weights * lerp(cos(a), cos(b), blend);
float rapid = smoothstep(0.14, 0.46, speed + Current.z * 0.65);
float shallow = 1.0 - smoothstep(0.32, 1.65, Bed.x);
float amp = run * (0.055 + 0.05 * rapid);
return float4((k1 * slope.x + k2 * slope.y + k3 * slope.z) * amp, crest * amp,
	run * (0.11 + 0.76 * rapid + 0.32 * shallow) * smoothstep(0.17, 0.85, crest));
"""

WATER_RIPPLE_HLSL = """
float2 q = P.xy / 100.0;  // the remake's texture plane (EI x, -y) is Unreal's (x, y)
float t = Ticks * 0.055;
// Both ripple textures use identical wrapping and filtering. Share the sampler for SM5 SSR.
float3 na = Texture2DSample(RippleA, RippleASampler, q * 0.055 + float2(0.010, 0.006) * t).xyz * 2.0 - 1.0;
float3 nb = Texture2DSample(RippleB, RippleASampler, q * 0.13 + float2(-0.008, 0.012) * t).xyz * 2.0 - 1.0;
// Surf (kind 3, + 48 on the phase) ripples at full strength (ei::water::rippleAmount).
float amount = floor(W.y / 16.0 + 0.001) > 2.5 ? 1.0 : clamp(0.25 + 0.65 * W.x, 0.25, 1.0);
float2 s = (na.xy * 0.6 + nb.xy * 0.4) * 0.35 * amount;
// gfx_water_current (water_current_shader.gd river_surface): the ripples
// advected down the current in two cross-faded phases (0.9 s), the second
// sampled at + (3.7, 1.9); still water keeps the drift x (1 - running).
float3 flow = Current;
float slope = length(flow.xy);
float running = smoothstep(0.015, 0.08, slope);
float sea = step(47.9, W.y);
float active = Fx * max(sea, running * (W.y < 16.0 ? 1.0 : 0.0));
float2 detail = q * float2(0.63, 1.15) + nb.xy * 0.27 + t * float2(0.081, -0.12);
if (running > 0.0) {
	float gain = min(0.5 + 2.5 * slope, 4.0) / max(slope, 0.00001);
	float widening = flow.z * gain * 0.9;
	float fold = min(1.0, 1.0 / max(widening, 0.0001));
	float2 shift = flow.xy * gain * 0.9 * fold;
	float pa = frac(t / 0.9), pb = frac(pa + 0.5);
	float wb = abs(1.0 - 2.0 * pa);
	float2 qa = q + float2(-shift.x, shift.y) * (pa - 0.5);
	float2 qb = q + float2(-shift.x, shift.y) * (pb - 0.5) + float2(3.7, 1.9);
	float2 ra = Texture2DSample(RippleA, RippleASampler, qa * 0.055).xy * 1.2 - 0.6 + Texture2DSample(RippleB, RippleASampler, qa * 0.13).xy * 0.8 - 0.4;
	float2 rb = Texture2DSample(RippleA, RippleASampler, qb * 0.055).xy * 1.2 - 0.6 + Texture2DSample(RippleB, RippleASampler, qb * 0.13).xy * 0.8 - 0.4;
	s = lerp(s, lerp(ra, rb, wb) * 0.35 * amount, running);
	float2 va = Texture2DSample(RippleA, RippleASampler, qa * 0.66).xy;
	float2 vb = Texture2DSample(RippleA, RippleASampler, qb * 0.66).xy;
	s += (lerp(va, vb, wb) - 0.5) * running * active * 2.45;
}
// Capillary ripples break up the reflection on long smooth faces.
float2 fine = Texture2DSample(RippleA, RippleASampler, detail).xy - 0.5;
s += active * (fine * 2.6 + (na.xy + nb.xy) * 0.57);
float2 calm = s * (1.0 - RippleShade);
// Fx (WaterFx, gfx_water): the original water (terrain.gd WATER_SHADER) has no rain rings.
if (Rain > 0.001 && Fx > 0.5) {
	float2 grid = q * 1.25;
	float2 base = floor(grid);
	float2 sum = 0;
	const float width = 0.075;
	for (int y = -1; y <= 1; ++y)
	for (int x = -1; x <= 1; ++x) {
		float2 cell = base + float2(x, y);
		float hx = frac(sin(cell.x * 127.1 + cell.y * 311.7) * 43758.5453);
		float hy = frac(sin(cell.x * 269.5 + cell.y * 183.3) * 43758.5453);
		float hz = frac(sin(cell.x * 419.2 + cell.y * 371.9) * 43758.5453);
		float age = frac(t * 0.85 + hz);
		float2 d = grid - cell - (0.2 + float2(hx, hy) * 0.6);
		float dist = length(d);
		float ring = dist - age * 0.8;
		float life = smoothstep(0.02, 0.10, age) * (1.0 - age) * (1.0 - age);
		float env = (1.0 - smoothstep(0.0, width, abs(ring))) * life;
		sum += d * (sin(ring * 3.14159 / width) * env / max(dist, 0.001));
	}
	s += sum * 0.28 * Rain;
}
s += Contact.xy + Swell.xy;
// WATER_FX_SHADER sn: the engine's light and reflections take a calmer surface
// (ripples x RippleShade; rain and contacts in full). The glint keeps them all.
Shade = normalize(float3(-(s.x - calm.x), -(s.y - calm.y), 1.0));
return normalize(float3(-s.x, -s.y, 1.0));
"""
# The liquid's surface (WATER_FX_SHADER; ei::water::surface), flagged per
# vertex in UV1.y (+ 16 swamp, + 32 lava). Lava: an opaque crust on the wave-free
# position, churning in place (GitHub #237), whose heat lavaHeat(n1, n2, grain) of three noise samples
# gives albedo tile x mix(0.08, 0.25, heat) and emission tile x mix(0.08,
# 3.8, heat^2) x (1, 0.75, 0.55) + (1, 0.35, 0.05) x heat^4 x 1.8, without
# the vertex specular. Swamp: the sediment of two slow noise layers tints the
# body from shallow to deep olive with depth (swampBody), alpha 0.72 .. 0.97
# fading in over 0.55 m. Returns the albedo; Op the opacity, Emis the emission.
WATER_SURFACE_HLSL = """
float kind = floor(W.y / 16.0 + 0.001);
float depth = max(Scene - Pixel, 0.0) / 100.0 * abs(normalize(V).z);
float2 q = P.xy / 100.0;
float t = Ticks * 0.055;
Op = saturate(A) * smoothstep(0.0, 0.25, depth);
// Fx (WaterFx): without gfx_water the original's alpha meets the shore without the soft fade.
if (Fx < 0.5) Op = saturate(A);
// gfx_water: each tile's average colour (ei::water::tileColours), cross-faded with its
// neighbours over a wobbly line (water_texture). Bilinear reads give the same weights
// as tileBlend at a tile's centre and edge and within 0.05 between them.
if (TileSize.x > 0.5) {
	float2 g = (float2(P.x - TileSize.z, TileSize.w - P.y)) / 200.0;
	float2 wob = float2(Noise.SampleLevel(NoiseSampler, g * 0.23, 0.0).a, Noise.SampleLevel(NoiseSampler, g * 0.23 + float2(0.37, 0.61), 0.0).a) - 0.5;
	Col = Tiles.SampleLevel(TilesSampler, (g + wob * 0.9) / TileSize.xy, 0.0).rgb;
}
// The wave specular (display bytes) joins the lit display colour as in
// light_code's ei_draw_colour, clamp(srgb(albedo) x d + s), d the original
// diffuse min(max([ambient], [sunlight] x N.L), 1) (ei::water::waveSpecularLinear).
float3 dl = min(max(Amb, SunL), 1.0);
// GitHub #266: the material's E (min(1, rgb x self_illum), UV2.y - 1) joins the sun as the original's
// max(ambient, min(E + sun, 1)): lava (rgb 0.8 0 0, self_illum 1) glows red day and night without gfx_water.
float3 em = min(Rgb * max(Em.y - 1.0, 0.0), 1.0);
float3 dle = max(dl, min(em + SunL, 1.0));
float3 alb = saturate(Col);
// select(): ray tracing shaders compile as HLSL 2021 (no vector ternaries).
float3 albS = select(alb <= 0.0031308, alb * 12.92, 1.055 * pow(alb, 1.0 / 2.4) - 0.055);
float3 base = saturate(albS * dl);
float3 sum = saturate(albS * dle + SpecS);
Emis = select(sum <= 0.04045, sum / 12.92, pow((sum + 0.055) / 1.055, 2.4)) - select(base <= 0.04045, base / 12.92, pow((base + 0.055) / 1.055, 2.4));
// pt_refraction (water_raytrace_scene.gd dielectric): under the path tracer
// clear water is a refracting medium absorbing (0.12, 0.035, 0.018) per metre
// (red first), its contact foam the only surface left over it; swamp liquid
// absorbs (0.48, 0.22, 0.6) per metre under its sediment colour; lava stays
// solid. Tr: the transmittance over 1 m (the engine's absorption medium).
PtOp = Foam * 0.55;
Tr = exp(-float3(0.12, 0.035, 0.018));
float surf = 0;
if (kind > 2.5) {
	// Breaking surf (ei::water::surfFoam): two foam samples, the plane x 0.32
	// drifting (0.015, -0.01) and x 0.7 drifting -(0.01, 0.02) per second (the
	// baked fbm stands in for the remake's foam noise), banded within 0.45 m of
	// the shore; the colour goes to 0.85 grey and alpha to 0.9 by foam x 0.7.
	float a = Texture2DSample(Noise, NoiseSampler, q * 0.32 + t * float2(0.015, -0.01)).a;
	float b = Texture2DSample(Noise, NoiseSampler, q * 0.7 - t * float2(0.01, 0.02)).a;
	float band = 1.0 - smoothstep(0.0, 0.45, depth);
	// CL-136: over the water's own 0.25 m shore fade, so the foam does not draw the waterline back in.
	surf = smoothstep(0.55, 0.75, a * 0.6 + b * 0.5 + band * 0.45 - 0.25) * band * smoothstep(0.0, 0.25, depth);
	kind = 0;
}
if (Swell.w > 0.001) {
	// Break up the moving lip at two scales. Use the actual bed for ray
	// hits, where scene depth is unavailable, and keep the raster shore soft.
	float2 uv = Rest.xy * 0.01;
	float cells = Texture2DSample(Noise, NoiseSampler, uv * 0.26 + 0.036 * t).a;
	float flecks = Texture2DSample(Noise, NoiseSampler, uv * 1.17 - 0.052 * t).a;
	float bubbles = Texture2DSample(Noise, NoiseSampler, uv * 2.41 + 0.09 * t).a;
	float density = 0.53 * cells + 0.32 * flecks + 0.15 * bubbles;
	float froth = smoothstep(0.48, 0.66, density + 0.085 * Swell.w);
	// Thin lacy edges surround the gaps as the wash dissolves.
	float lace = 1.0 - smoothstep(0.015, 0.07, abs(flecks + 0.24 * bubbles - 0.59));
	float white = saturate(Swell.w) * (0.035 + 0.965 * max(froth, lace * 0.68));
	surf = max(surf, white * smoothstep(0.0, 0.25, depth));
	PtOp = max(PtOp, white * smoothstep(0.0, 0.25, Em.x) * 0.7);
}
if (kind > 1.5) {
	// GitHub #237: the crust rides the vertex waves as the original's tile texture does (Rest: the position without
	// the waves), and churns in place: its two heat layers drift opposite ways (ei::water::LavaChurn), so the whole
	// plane no longer slides one way across the channel. The original's lava has no texture motion of its own.
	float2 c = Rest.xy / 100.0;
	float2 d = t * float2(0.06, 0.04);
	float eddy = Texture2DSample(Noise, NoiseSampler, (c - d * 0.5) * 0.04).a;
	float2 warp = (eddy - 0.5) * 0.035 / 0.04;
	float n1 = Texture2DSample(Noise, NoiseSampler, (c + warp - d) * 0.045).a;
	float n2 = Texture2DSample(Noise, NoiseSampler, (c + d * 1.5) * 0.11).a;
	float grain = Texture2DSample(Noise, NoiseSampler, (c - d) * 0.48 + warp * 0.08).a;
	float heat = smoothstep(0.32, 0.68, n1 * 0.4 + n2 * 0.4 + grain * 0.2);
	Op = 1.0;
	PtOp = 1.0;
	Emis = Col * lerp(0.08, 3.8, heat * heat) * float3(1.0, 0.75, 0.55) + float3(1.0, 0.35, 0.05) * pow(heat, 4.0) * 1.8;
	return Col * lerp(0.08, 0.25, heat);
}
if (kind > 0.5) {
	float broad = Texture2DSample(Noise, NoiseSampler, q * 0.023 + float2(0.0006, -0.0004) * t).a;
	float eddy = Texture2DSample(Noise, NoiseSampler, q * 0.071 + float2(-0.001, -0.0007) * t).a;
	float sediment = smoothstep(0.22, 0.78, broad * 0.7 + eddy * 0.3);
	float tint = 1.0 - exp(-depth * lerp(0.6, 0.9, sediment));
	float3 shallow = pow(float3(lerp(0.28, 0.23, sediment), lerp(0.36, 0.39, sediment), lerp(0.16, 0.20, sediment)), 2.2);
	float3 deep = pow(float3(lerp(0.10, 0.15, sediment), lerp(0.21, 0.27, sediment), lerp(0.10, 0.13, sediment)), 2.2);
	Op = (0.72 + 0.25 * (1.0 - exp(-depth * 1.8))) * smoothstep(0.0, 0.55, depth);
	PtOp = 0.72;
	Tr = exp(-float3(0.48, 0.22, 0.6));
	float3 body = lerp(shallow, deep, tint);
	Emis = 0;
	// Sampled lighting drives the same display-space diffuse as clear water.
	if (WaterEmit.x > 0.0) {
		float3 displayBody = select(body <= 0.0031308, body * 12.92, 1.055 * pow(body, 1.0 / 2.4) - 0.055);
		displayBody = saturate(displayBody * dl);
		body = select(displayBody <= 0.04045, displayBody / 12.92, pow((displayBody + 0.055) / 1.055, 2.4));
		Emis = body * WaterEmit / max(WaterLight, 0.001);
		return float3(0, 0, 0);
	}
	return body;
}
// Sampled lighting: the original lit colour in display space, in terms of the light it is
// shown under (WaterEmit, below). Water stays out of the remake's tracer.
float3 foamCol = float3(0.85, 0.85, 0.85);
if (WaterLight.x > 0.0) {
	// gfx.gd light(): shadow mix(0.5, 1, attenuation) on the display colour; here the land's own.
	float3 lit = base;
	// The foam is part of the albedo there (water_interaction_shader.gd t = mix(t, 0.85, foam)), so it takes
	// the same light: srgb(0.85) x d. At the engine's 0.85 x light the shore's rim stayed cream at dusk.
	float3 litFoam = saturate(0.9301 * dl);
	if (LandSunSize.x > 0.5) {
		float land = lerp(0.5, 1.0, LandSun.SampleLevel(LandSunSampler, (float2(P.x - LandSunSize.z, LandSunSize.w - P.y) / 100.0 + 0.5) / LandSunSize.xy, 0.0).r);
		lit *= land;
		litFoam *= land;
	}
	// GitHub #266: the material's own E is not shadowed.
	lit = max(lit, saturate(albS * em));
	Col = select(lit <= 0.04045, lit / 12.92, pow((lit + 0.055) / 1.055, 2.4)) / max(WaterLight.rgb, 0.001);
	foamCol = select(litFoam <= 0.04045, litFoam / 12.92, pow((litFoam + 0.055) / 1.055, 2.4)) / max(WaterLight.rgb, 0.001);
}
// Thinner crests transmit more light. Use the local water light so this
// still reads in overhead views and does not glow in shadow or at night.
float facing = dot(N.xy, GlintL.xy);
float lift = clamp(1.8 * Swell.z + facing * saturate(length(Swell.xy) * 18.0), -0.42, 0.55);
Col *= 1.0 + lift * 0.58;
Col += foamCol * float3(0.043, 0.115, 0.119) * max(lift, 0.0);
// Contact foam turns the colour and alpha to 0.85 by foam x 0.55 (within the soft shore when gfx_water is on).
Op = lerp(Op, max(Op, 0.85 * (Fx > 0.5 ? smoothstep(0.0, 0.25, depth) : 1.0)), Foam * 0.55);
float3 c = lerp(Col, foamCol, Foam * 0.55);
Op = lerp(Op, 0.9, surf * 0.7);
// The sun (or moon) glint (ei::water::glint): linear(min(sun, 1)) x 0.4 x
// 20 / 255 x max(n.h, 0)^900 x (1 - foam) x shore, the light above the
// horizon. The remake's emission is divided by the blend's alpha, so the
// glint is not thinned by it.
float3 H = normalize(normalize(GlintL) + normalize(V));
float g = GlintL.z > 0.0 && Fx > 0.5 ? 0.4 * 20.0 / 255.0 * pow(saturate(dot(normalize(N), H)), 900.0) * (1.0 - surf) * smoothstep(0.0, 0.25, depth) : 0.0;
Emis += GlintCol * g / max(Op, 0.05);
float3 shown = lerp(c, foamCol, surf * 0.7);
if (WaterEmit.x > 0.0) {
	Emis += shown * WaterEmit;
	return float3(0, 0, 0);
}
return shown;
"""
# CL-136: the shore fade from the vertex depth (UV2 = depth in metres, 1); a mesh without it (flag 0)
# keeps the full surface. (Not WATER_SHORE_HLSL below, the unused scene-depth fade, which shadowed this one.)
WATER_SHORE_DEPTH_HLSL = """
return D.y > 0.5 ? smoothstep(0.0, 0.35, D.x) : 1.0;
"""
# Camera-space border fog cannot hide a map rim hit by a reflection ray.
# Fade the scene reflection toward the analytic sky term when its ray leaves
# the map through the fog band. Inward rays retain their local reflections.
WATER_BORDER_REFLECTION_HLSL = """
Coverage = 0.0;
EdgeFade = 1.0;
float kind = floor(W.y / 16.0 + 0.001);
if (Bounds.z <= Bounds.w || kind == 2.0) return 1.0;
float2 p = float2(P.x, -P.y) / 100.0;
// A translucent surface's scene depth belongs to the submerged terrain.
// Use the water position for coverage so that terrain's outline cannot show
// through the fogged outer strip, even with scene reflections turned off.
float2 band = max(max(Bounds.z - p, p - (Bounds.xy - Bounds.z)), 0.0);
float fog = saturate(length(band) / (Bounds.z - Bounds.w));
Coverage = lerp(fog, fog * fog, step(2.0, Bounds.w));
// Fade the final water tiles out against the already fogged background.
float2 edge = min(p, Bounds.xy - p);
EdgeFade = smoothstep(0.0, Bounds.w, min(edge.x, edge.y));
float3 reflected = reflect(-normalize(V), normalize(N));
float2 ray = float2(reflected.x, -reflected.y);
float2 rim = lerp(p, Bounds.xy - p, step(0.0, ray));
float2 exits = select(abs(ray) > 0.0001, max(rim, 0.0) / max(abs(ray), 0.0001), float2(1e6, 1e6));
float exitDistance = min(exits.x, exits.y);
return min(1.0 - Coverage, smoothstep(Bounds.w, Bounds.z, exitDistance));
"""
# The Godot remake's water_sky_colour softens saturated blue over the
# bog's olive body and caps the sky's weight at grazing angles.
# CL-489: MirrorSpecular (AEIMapActor::SetWaterMirrorStrength; x water, y bog, z on) lifts the Specular
# halfway to Godot's mirror strength while the planar mirror is shown (ei::watermirror::mirrorSpecular).
WATER_SKY_REFLECTION_HLSL = """
float kind = floor(W.y / 16.0 + 0.001);
Specular = (Mirror.z > 0.5 ? (kind == 1.0 ? Mirror.y : Mirror.x) : (kind == 1.0 ? 0.1 : 0.25)) * Visibility;
if (kind != 1.0) return Sky * Fresnel;
float3 positiveSky = max(Sky, 0.0);
float luminance = dot(positiveSky, float3(0.2126, 0.7152, 0.0722));
float blue = saturate((positiveSky.b - positiveSky.r) / max(luminance, 0.001));
return lerp(Sky, luminance * float3(0.72, 0.86, 0.52), blue * 0.92) * min(Fresnel, 0.45);
"""
# gfx_water_interaction (water_interaction_shader.gd water_unit_contact;
# ei::water::unitContact with the river streak): per wading unit (rows of
# the 16 x 3 Contacts texture: EI position and radius; heading, speed, motion;
# presence, phase) a ring at the body and a diverging wake behind a moving
# one; fading out from 30 to 55 m. Returns the Unreal plane slope and foam.
WATER_CONTACT_HLSL = """
float3 o = float3(0, 0, 0);
if (Count < 0.5) {
	return o;
}
float3 p = float3(P.x / 100.0, -P.y / 100.0, P.z / 100.0);
float footprint = length(fwidth(P.xy / 100.0));
// With a river current (the baked Flow, EI xy) the height test follows its
// slope and a downstream foam streak trails each body (river_velocity, the
// 0.9 s river phase).
bool hasCurrent = FlowSize.x > 1.0;
float2 current = (hasCurrent && p.x >= 0.0 && p.y >= 0.0 && p.x <= FlowSize.x - 1.0 && p.y <= FlowSize.y - 1.0)
	? Flow.SampleLevel(FlowSampler, float2((p.x + 0.5) / FlowSize.x, (p.y + 0.5) / FlowSize.y), 0).xy : float2(0, 0);
float currentLen = length(current);
float2 velocity = current * (min(0.5 + 2.5 * currentLen, 4.0) * smoothstep(0.015, 0.08, currentLen) / max(currentLen, 0.00001));
float flowSpeed = length(velocity);
float riverPhase = frac(Ticks * 0.055 / 0.9);
float2 slope = 0;
float foam = 0;
for (int i = 0; i < 16; ++i) {
	if (i >= (int)Count) break;
	float4 a = Contacts.Load(int3(i, 0, 0));
	float4 b = Contacts.Load(int3(i, 1, 0));
	float4 c = Contacts.Load(int3(i, 2, 0));
	float bw = a.w;
	float2 q = p.xy - a.xy;
	float reach = min(5.0, 1.0 + b.z * 0.9 + bw * 2.0);
	float tail = min(4.0, max(0.4, bw * 6.0));
	float box = hasCurrent ? max(reach, bw + tail) : reach;
	if (max(abs(q.x), abs(q.y)) > box || abs(p.z - a.z + dot(current, q)) > 0.3) continue;
	float dist = max(length(q), 0.001);
	float2 radial = q / dist;
	float width = max(0.045, footprint * 1.3);
	float radius = bw * (1.0 + 0.015 * sin(Phase + c.y));
	float rim = dist - radius;
	float ring = exp(-rim * rim / (width * width));
	float moving = b.w * saturate(b.z / 3.0);
	slope += radial * ((-2.0 * rim / (width * width)) * ring * 0.0045 * c.x);
	float breakup = 0.6 + 0.4 * sin(p.x * 19.0 + c.y) * sin(-p.y * 17.0 + Phase);
	foam = max(foam, ring * breakup * (0.28 + 0.50 * moving) * c.x);
	if (flowSpeed > 0.001) {
		float2 dir = velocity / flowSpeed;
		float along = dot(q, dir);
		if (along > bw * 0.6 && along < bw + tail) {
			float side = dot(q, float2(-dir.y, dir.x));
			float sband = max(bw * 0.45 + along * 0.08, footprint * 1.5);
			float shape = exp(-side * side / (sband * sband));
			float sfade = smoothstep(bw * 0.6, bw * 1.3, along) * (1.0 - smoothstep(bw + tail * 0.3, bw + tail, along));
			float pa = riverPhase, pb = frac(riverPhase + 0.5);
			float wa = 0.65 + 0.35 * cos((along - flowSpeed * (pa - 0.5) * 0.9) * 15.0 + c.y);
			float wb = 0.65 + 0.35 * cos((along - flowSpeed * (pb - 0.5) * 0.9) * 15.0 + c.y + 2.7);
			foam = max(foam, shape * sfade * lerp(wa, wb, abs(1.0 - 2.0 * pa)) * smoothstep(0.015, 0.08, currentLen) * c.x * 0.32);
		}
	}
	float behind = -dot(q, b.xy);
	if (behind > 0.0 && behind < reach && b.w > 0.001) {
		float2 across = float2(-b.y, b.x);
		float side = dot(q, across);
		float arm = abs(side) - (bw + behind * 0.36);
		float band = max(0.10 + behind * 0.04, footprint * 1.5);
		float crest = exp(-arm * arm / (band * band));
		float fade = smoothstep(0.0, max(bw, 0.1), behind) * (1.0 - smoothstep(reach * 0.55, reach, behind));
		float wake = 0.65 + 0.35 * cos(behind * 10.0 - Phase * 2.0);
		float s = side >= 0.0 ? 1.0 : -1.0;
		float2 gradient = s * across + 0.36 * b.xy;
		slope += gradient * ((-2.0 * arm / (band * band)) * crest * fade * wake * 0.012 * moving);
		foam = max(foam, crest * fade * wake * breakup * 0.14 * moving * c.x);
	}
}
float view = 1.0 - smoothstep(30.0, 55.0, Dist / 100.0);
slope = clamp(slope, -0.35, 0.35) * view;
return float3(slope.x, -slope.y, clamp(foam, 0.0, 0.8) * view);
"""
# gfx_water_waves (water_wave_shader.gd water_propagating_wave; ei::water::
# waves): the 128 x 128 WaveField (height, previous, trail, mean surface per
# 0.25 m cell, Godot x / z = Unreal x / y) over the window (origin x / y m,
# 1 / 32 m, on). Its slope (-gradient over 0.5 m, clamped to 0.3) adds to the
# contacts' and its trail x 0.22 to their foam where the pixel's height is
# within 0.35 .. 0.7 m of the cell's mean surface, the pixel footprint under
# 0.25 .. 0.8 m and the camera within 30 .. 55 m; not on swamps (UV1.y + 16).
WATER_WAVE_HLSL = """
float3 o = Contact;
if (Window.w < 0.5 || int(floor(W.y / 16.0)) == 1) {
	return o;
}
float2 g = P.xy / 100.0;
float2 uv = (g - Window.xy) * Window.z;
if (any(uv < 0.01) || any(uv > 0.99)) {
	return o;
}
float4 f = Field.SampleLevel(FieldSampler, uv, 0);
float level = 1.0 - smoothstep(0.35, 0.7, abs(P.z / 100.0 - f.w));
float t = 1.0 / 128.0;
float2 grad = float2(Field.SampleLevel(FieldSampler, uv + float2(t, 0.0), 0).r - Field.SampleLevel(FieldSampler, uv - float2(t, 0.0), 0).r,
	Field.SampleLevel(FieldSampler, uv + float2(0.0, t), 0).r - Field.SampleLevel(FieldSampler, uv - float2(0.0, t), 0).r) / 0.5;
float footprint = max(length(ddx(g)), length(ddy(g)));
float k = level * (1.0 - smoothstep(0.25, 0.8, footprint)) * (1.0 - smoothstep(30.0, 55.0, Dist / 100.0));
o.xy += clamp(-grad, -0.3, 0.3) * k;
o.z = max(o.z, f.z * 0.22 * k);
return o;
"""
# Snow piles (Rise.y 1) also flatten under the snow tracks: the compacted
# depth over 0.15 m, faded with the track's age like the land's.
# terrain.gd LAND vertex() soft_tracks: the subdivided snow tiles (UV2.x the
# dense-tile mask, ei::surface::SoftLayer::trackMask) pressed by the track
# field's height (depression and bank, compression already in the stamps),
# fading over 240 + 60 s as the shading does. The soft layer's lift is baked
# into the vertices.
LAND_TRACK_WPO_HLSL = """
// Coarse land (UV2.y 0): the tiles a dense patch covers (SoftTiles at the
// tile, UV1) collapse onto their centre's vertical, which leaves no area.
if (Mask.y < 0.5) {
	if (Size.x >= 1.0 && Tiles.SampleLevel(TilesSampler, (Tile.xy + 0.5) / Size.xy, 0).r > 0.5) {
		float2 centre = float2((Tile.x * 2.0 + 1.0) * 100.0, -(Tile.y * 2.0 + 1.0) * 100.0);
		return float3(centre - P.xy, -10.0);
	}
	return float3(0.0, 0.0, 0.0);
}
float dz = 0.0;
if (Mask.x > 0.0 && Origin.z >= 1.0) {
	float2 uv = (float2(P.x / 100.0, -P.y / 100.0) - Origin.xy) / Origin.z;
	if (all(uv >= 0.0) && all(uv <= 1.0)) {
		float4 s = Track.SampleLevel(TrackSampler, uv, 0);
		if (s.w > 0.0) dz = (s.y * (1.0 - smoothstep(0.05, 0.30, s.x)) - s.x) * s.w * saturate((240.0 - max(Now - s.z, 0.0)) / 60.0);
	}
}
return float3(0.0, 0.0, dz * Mask.x * 100.0);
"""
MOUND_WPO_HLSL = """
float fd = distance(P.xy, Focus.xy) / 100.0;
float fade = 1.0 - smoothstep(24.0, 32.0, fd);
float cut = 0.0;
if (Rise.y > 0.5 && Origin.z >= 1.0) {
	float2 uv = (float2(P.x / 100.0, -P.y / 100.0) - Origin.xy) / Origin.z;
	if (all(uv >= 0.0) && all(uv <= 1.0)) {
		float4 t = Track.SampleLevel(TrackSampler, uv, 0);
		if (t.w > 0.0) cut = saturate(t.x * saturate((240.0 - max(Now - t.z, 0.0)) / 60.0) / 0.15);
	}
}
return float3(0.0, 0.0, -Rise.x * (1.0 - fade * (1.0 - cut)) * 100.0);
"""
# GitHub #236 (game.exe 0x6c1bc0 / 0x6c3e40): the original's animated liquid tiles. TileFrames holds each 2 x 2 m
# tile's frame (R) and its place in its atlas (G, code & 63) as bytes (ei::water::tileAnimTexels); frame k shows the
# k-th next tile of the same atlas. Size: the tiles (x, y) and the terrain origin (Unreal cm, as WaterTileSize);
# Atlas: tiles per atlas row and the packed atlas count (AtlasRemap: v = (atlas + v) / count, rows from the bottom).
WATER_TILE_FRAME_HLSL = """
if (Size.x < 0.5 || Atlas.x < 0.5) {
	return UV;
}
float2 c = floor(float2(P.x - Size.z, Size.w - P.y) / 200.0);
if (any(c < 0.0) || c.x >= Size.x || c.y >= Size.y) {
	return UV;
}
float2 f = round(Frames.Load(int3(int2(c), 0)).rg * 255.0);
if (f.x < 0.5) {
	return UV;
}
float per = Atlas.x;
float next = f.y + f.x;
float dc = fmod(next, per) - fmod(f.y, per);
float dr = floor(next / per) - floor(f.y / per);
return UV + float2(dc / per, -dr / (per * Atlas.y));
"""
WATER_SHORE_HLSL = """
float depth = max(Scene - Pixel, 0.0) / 100.0 * abs(normalize(V).z);
return saturate(A) * smoothstep(0.0, 0.25, depth);
"""


def water(weather):
    # The liquid tile texture at the map material's alpha (vertex A; its colour is
    # not the body's, terrain.gd), with the original vertex waves and specular (Waves = 1).
    m = fresh_material("M_EIWater")
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    # gfx_water_reflections Ray traced: Lumen's mirror reflections on the front layer.
    m.set_editor_property("allow_front_layer_translucency", True)
    tex = texture_sample(m, -700, 0)
    # GitHub #236: the animated liquid tiles' frame (AEIMapActor's TileFrames) shifts the atlas UV.
    frames = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1300, -300)
    frames.set_editor_property("parameter_name", "TileFrames")
    frames.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    frames.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    frame_size = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, -200)
    frame_size.set_editor_property("parameter_name", "TileFrameSize")
    frame_size.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    frame_atlas = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, -100)
    frame_atlas.set_editor_property("parameter_name", "TileFrameAtlas")
    frame_atlas.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    # GitHub #272: the tile is found from the wave-free position. With the vertex waves the cell boundary slid across
    # the tile's own UVs, so a strip of each tile showed its neighbour's frame (squares inside squares). The original
    # writes each frame into its own tile's vertex UVs (0x6c3e40), which no wave moves.
    frame_rest = MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, -500)
    frame_rest.set_editor_property("world_position_shader_offset", unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    base_uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, -400)
    frame_uv = custom_node(m, WATER_TILE_FRAME_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT2, {
        "UV": (base_uv, ""), "P": (frame_rest, ""),
        "Frames": (frames, ""), "Size": (frame_size, "RGBA"), "Atlas": (frame_atlas, "RGBA")},
        -1000, -300, "EI animated liquid tiles")
    MEL.connect_material_expressions(frame_uv, "", tex, "UVs")
    # GitHub #272: the mip comes from the tile's own UVs. The pixels a quad lends across a tile's edge looked up the
    # neighbour's frame, the shifted UVs jumped by a whole atlas tile there, and the sample took a far mip: dashed
    # lines along the tile borders wherever the neighbours' frames differ.
    tex.set_editor_property("mip_value_mode", unreal.TextureMipValueMode.TMVM_DERIVATIVE)
    for pin, op in (("DDX(UVs)", unreal.MaterialExpressionDDX), ("DDY(UVs)", unreal.MaterialExpressionDDY)):
        d = MEL.create_material_expression(m, op, -1000, -150 if op is unreal.MaterialExpressionDDX else -100)
        MEL.connect_material_expressions(base_uv, "", d, "")
        MEL.connect_material_expressions(d, "", tex, pin)
    vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -700, 250)
    def scalar(name, value, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node

    uv1 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 700)
    uv1.set_editor_property("coordinate_index", 1)
    grad = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 1500)
    grad.set_editor_property("parameter_name", "Gradient")
    grad.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    grad_xy = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -1100, 1500)
    grad_xy.set_editor_property("r", True)
    grad_xy.set_editor_property("g", True)
    MEL.connect_material_expressions(grad, "", grad_xy, "")
    rgb = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -1100, 1600)
    rgb.set_editor_property("r", True)
    rgb.set_editor_property("g", True)
    rgb.set_editor_property("b", True)
    MEL.connect_material_expressions(vc, "", rgb, "")
    inputs = {"P": MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 600),
              "W": uv1, "Phase": scalar("WavePhase", 6.2831854820251465, 800), "Ticks": scalar("WaveTicks", 0.0, 900),
              "Amplitude": scalar("WaveAmplitude", 0.12, 1000), "Force": scalar("WaveForce", 0.4, 1100),
              "Enable": scalar("Waves", 0.0, 1200), "Grad": grad_xy, "Rgb": rgb}
    custom = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, -800, 800)
    custom.set_editor_property("code", WAVE_HLSL)
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("description", "EI water waves")
    pins = []
    for k in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", k)
        pins.append(pin)
    custom.set_editor_property("inputs", pins)
    extra = unreal.CustomOutput()
    extra.set_editor_property("output_name", "Spec")
    extra.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("additional_outputs", [extra])
    for k, node in inputs.items():
        MEL.connect_material_expressions(node, "", custom, k)
    # The per-vertex specular reaches the pixels as the original's vertex
    # colour did; its bytes are display (sRGB) values, added to the result.
    interp = MEL.create_material_expression(m, unreal.MaterialExpressionVertexInterpolator, -500, 900)
    MEL.connect_material_expressions(custom, "Spec", interp, "VS")
    # gfx_water (terrain.gd WATER_FX_SHADER, ei::water): two drifting ripple
    # normal layers (0.055 and 0.13 per metre, weights 0.6 / 0.4, gain 0.35 x
    # the material's ripple amount) and, in rain, the remake's rain rings, as a
    # world-space normal; the engine reflects sky and scene. The shore fades
    # in over 0.25 m of vertical depth (the scene depth behind the surface).
    m.set_editor_property("tangent_space_normal", False)
    flow = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1300, 2100)
    flow.set_editor_property("parameter_name", "Flow")
    flow.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    flow_size = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 2200)
    flow_size.set_editor_property("parameter_name", "FlowSize")
    flow_size.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    water_fx = scalar("WaterFx", 1.0, 4100)
    foam_noise = noise_texture(m, "Foam", -1300, 2300)
    tile_size = vector_param(m, "WaterTileSize", -1300, 3400)
    # UV2 carries the depth at rest and 1 + the material's self illumination.
    emission_uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 4000)
    emission_uv.set_editor_property("coordinate_index", 2)
    coast_uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1800, 500)
    coast_uv.set_editor_property("coordinate_index", 3)
    # Decode the angle before interpolation. At a west-facing bank angles
    # straddle -pi and pi. Flip EI y to get the gradient in Unreal space.
    coast = custom_node(m, "return float3(UV.x, cos(UV.y), -sin(UV.y));",
                        unreal.CustomMaterialOutputType.CMOT_FLOAT3, {"UV": (coast_uv, "")},
                        -1600, 500, "EI shore distance and heading")
    front = MEL.create_material_expression(m, unreal.MaterialExpressionVertexInterpolator, -1400, 500)
    MEL.connect_material_expressions(coast, "", front, "VS")
    current = custom_node(m, """
float2 p = (Rest.xy - Origin.zw) * float2(0.01, -0.01);
if (Size.x <= 1.0 || any(p < 0.0) || any(p > Size.xy - 1.0)) return 0;
return Flow.SampleLevel(FlowSampler, (p + 0.5) / Size.xy, 0).xyz;
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Rest": (frame_rest, ""), "Flow": (flow, ""), "Size": (flow_size, ""),
        "Origin": (tile_size, "RGBA")},
        -1550, 2100, "EI current at rest position")

    def swell(shore_data, y):
        return custom_node(m, WATER_SWELL_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
            "Rest": (frame_rest, ""), "W": (uv1, ""), "Bed": (emission_uv, ""), "Coast": (shore_data, ""),
            "Current": (current, ""), "Noise": (foam_noise, ""), "Force": (inputs["Force"], ""), "Ticks": (inputs["Ticks"], ""),
            "Enable": (inputs["Enable"], ""), "Fx": (water_fx, "")}, -1000, y, "EI shore and river waves")

    # Converge horizontally towards the rising crests. The existing
    # displacement remains unmodified on still liquids and the Original preset.
    displaced = custom_node(m, """
float sea = step(47.9, W.y) * Fx;
float run = smoothstep(0.015, 0.08, length(Current.xy)) * Fx * (W.y < 16.0 ? 1.0 : 0.0);
float3 drift = Original * (1.0 - max(sea, run) * 0.93);
return drift + float3(Swell.xy * (sea * 48.0), Swell.z * 100.0);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Original": (custom, ""), "Swell": (swell(coast, 450), ""), "W": (uv1, ""),
        "Current": (current, ""), "Fx": (water_fx, "")}, -450, 450, "EI wave displacement")
    offset = mobile_pick(m, displaced, "", custom, "", -200, 450)
    MEL.connect_material_property(offset, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    sea_state = mobile_switch(m, swell(front, 1650), (0, 0, 0, 0), -900, 1650)
    contacts = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1300, 2500)
    contacts.set_editor_property("parameter_name", "Contacts")
    contacts.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    contact = custom_node(m, WATER_CONTACT_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (inputs["P"], ""), "Contacts": (contacts, ""),
        "Count": (scalar("ContactCount", 0.0, 2600), ""),
        "Phase": (scalar("ContactPhase", 0.0, 2700), ""),
        "Dist": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -1300, 2800), ""),
        "Flow": (flow, ""), "FlowSize": (flow_size, ""), "Ticks": (inputs["Ticks"], "")},
        -1000, 2500, "EI unit water contacts")
    window = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 2900)
    window.set_editor_property("parameter_name", "WaveWindow")
    window.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    field = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1300, 3000)
    field.set_editor_property("parameter_name", "WaveField")
    field.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    contact = custom_node(m, WATER_WAVE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Contact": (contact, ""), "P": (inputs["P"], ""), "W": (uv1, ""), "Field": (field, ""), "Window": (window, "RGBA"),
        "Dist": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -1300, 3100), "")},
        -900, 2700, "EI propagating water waves")
    # WaterFx: 1 with gfx_water, 0 for the original water (AEIMapActor): no rain rings, glint or soft shore.
    ripple = custom_node(m, WATER_RIPPLE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (inputs["P"], ""), "W": (uv1, ""), "Ticks": (inputs["Ticks"], ""), "Fx": (water_fx, ""),
        "RippleA": (noise_texture(m, "RippleA", -1300, 1800), ""), "RippleB": (noise_texture(m, "RippleB", -1300, 1900), ""),
        "Rain": (collection_param(m, weather, "Rain", -1300, 2000), ""),
        "Current": (current, ""), "Swell": (sea_state, ""), "Contact": (contact, ""),
        "RippleShade": (scalar("RippleShade", 1.0, 3300), "")}, -800, 1800, "EI water ripples",
        (("Shade", unreal.CustomMaterialOutputType.CMOT_FLOAT3),))
    # On phones the surface is flat: the ripple, contact and wave passes (two noise layers, rain rings, up to 16
    # contacts) cost the Retroid Pocket 5 about 4 ms a frame at 1080p over zone1's swamp and sea, and the phone draws
    # no reflections for them to bend (records/android-rp5-2026-11-08.md). Desktop keeps them.
    flat = MEL.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -700, 1750)
    flat.set_editor_property("constant", unreal.LinearColor(0, 0, 1, 0))
    ripple_shade = mobile_pick(m, ripple, "Shade", flat, "", -600, 1800)
    ripple_normal = mobile_pick(m, ripple, "", flat, "", -600, 1850)
    MEL.connect_material_property(ripple_shade, "", unreal.MaterialProperty.MP_NORMAL)
    contact_mask = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -700, 2500)
    contact_mask.set_editor_property("b", True)
    MEL.connect_material_expressions(contact, "", contact_mask, "")
    contact_foam = mobile_switch(m, contact_mask, 0.0, -600, 2500)
    # A: the original's alpha, the map material's (SELECTARG1 diffuse;
    # terrain.gd mat_a), unscaled.
    land_sun = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1300, 3700)
    land_sun.set_editor_property("parameter_name", "LandSun")
    land_sun.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    land_sun.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    land_sun_size = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 3800)
    land_sun_size.set_editor_property("parameter_name", "LandSunSize")
    land_sun_size.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    tiles = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1300, 3500)
    tiles.set_editor_property("parameter_name", "WaterTiles")
    tiles.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    # GitHub #237: the lava crust's place without the vertex waves, so it sways with the surface.
    rest = MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 3900)
    rest.set_editor_property("world_position_shader_offset", unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    # GitHub #266: UV2.y = 1 + the material's self_illum (ei::water::vertexEmission).
    surface = custom_node(m, WATER_SURFACE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Swell": (sea_state, ""),
        "Rest": (rest, ""), "Col": (tex, "RGB"), "A": (vc, "A"), "Rgb": (rgb, ""), "Em": (emission_uv, ""), "SpecS": (interp, ""), "Tiles": (tiles, ""), "TileSize": (tile_size, "RGBA"), "WaterLight": (vector_param(m, "WaterLight", -700, 3600), "RGB"), "WaterEmit": (vector_param(m, "WaterEmit", -700, 3700), "RGB"),
        "Amb": (vector_param(m, "LightAmbient", -700, 2000), "RGB"), "SunL": (vector_param(m, "LightSun", -700, 2100), "RGB"),
        "N": (ripple_normal, ""), "GlintL": (vector_param(m, "GlintLight", -700, 2600), "RGB"), "GlintCol": (vector_param(m, "GlintColour", -700, 2700), "RGB"), "W": (uv1, ""), "P": (inputs["P"], ""),
        "Ticks": (inputs["Ticks"], ""), "Noise": (foam_noise, ""),
        "LandSun": (land_sun, ""), "LandSunSize": (land_sun_size, "RGBA"),
        "Scene": (MEL.create_material_expression(m, unreal.MaterialExpressionSceneDepth, -700, 2200), ""),
        "Pixel": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -700, 2300), ""),
        "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -700, 2400), ""),
        "Foam": (contact_foam, ""), "Fx": (water_fx, "")},
        -400, 2200, "EI liquid surface",
        ("Op", ("Emis", unreal.CustomMaterialOutputType.CMOT_FLOAT3), "PtOp", ("Tr", unreal.CustomMaterialOutputType.CMOT_FLOAT3)))
    # The remake reflects its flat [sky] (R = ei_lin(ei_sky), Fresnel 0.02 +
    # 0.98 (1 - n.v)^5); the engine's reflection falls back to the sky light,
    # whose capture holds [ambient]. SkyReflect (AEIMapActor: [sky] - [ambient]
    # as radiance) x the same Fresnel moves it to [sky]; a negative channel
    # cannot take light away, so the sum stops at 0.
    fresnel = MEL.create_material_expression(m, unreal.MaterialExpressionFresnel, -400, 2600)
    fresnel.set_editor_property("exponent", 5.0)
    fresnel.set_editor_property("base_reflect_fraction", 0.02)
    sky_reflect = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -400, 2700)
    sky_reflect.set_editor_property("parameter_name", "SkyReflect")
    sky_reflect.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    bounds = vector_param(m, "WaterReflectionBounds", -1300, 3900)
    border = custom_node(m, WATER_BORDER_REFLECTION_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "W": (uv1, ""), "P": (inputs["P"], ""), "N": (ripple_shade, ""), "Bounds": (bounds, "RGBA"),
        "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -1300, 4000), "")},
        -800, 3900, "EI water map rim", ("Coverage", "EdgeFade"))
    roughness = custom_node(m, "return lerp(1.0, 0.05, Visibility);", unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                            {"Visibility": (border, "")}, -400, 3900, "EI reflection roughness near map rim")
    MEL.connect_material_property(roughness, "", unreal.MaterialProperty.MP_ROUGHNESS)
    mirror_specular = vector_param(m, "MirrorSpecular", -400, 2800)
    mirror_specular.set_editor_property("default_value", unreal.LinearColor(0.25, 0.1, 0.0, 0.0))
    sky_term = custom_node(m, WATER_SKY_REFLECTION_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                           {"W": (uv1, ""), "Fresnel": (fresnel, ""), "Sky": (sky_reflect, "RGB"), "Visibility": (border, ""),
                            "Mirror": (mirror_specular, "RGBA")},
                           -200, 2650, "EI liquid sky reflection", ("Specular",))
    # CL-136: the water's depth at its vertices (UV2: metres, flag 1), the shore fade that needs no
    # scene depth: the reflections and the path tracer's refraction thin out over the last 0.35 m.
    shore_uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -600, 2700)
    shore_uv.set_editor_property("coordinate_index", 2)
    shore = custom_node(m, WATER_SHORE_DEPTH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                        {"D": (shore_uv, "")}, -400, 2700, "EI liquid shore fade")
    shore_spec = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -50, 2700)
    MEL.connect_material_expressions(sky_term, "Specular", shore_spec, "A")
    MEL.connect_material_expressions(shore, "", shore_spec, "B")
    MEL.connect_material_property(shore_spec, "", unreal.MaterialProperty.MP_SPECULAR)
    emissive = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, -50, 2400)
    MEL.connect_material_expressions(surface, "Emis", emissive, "A")
    MEL.connect_material_expressions(sky_term, "", emissive, "B")
    emissive_clamp = MEL.create_material_expression(m, unreal.MaterialExpressionMax, 100, 2400)
    MEL.connect_material_expressions(emissive, "", emissive_clamp, "A")
    MEL.connect_material_expressions(constant(m, 0.0, -50, 2500), "", emissive_clamp, "B")
    # pt_refraction: the path tracer bends rays through the water (IOR 1.333)
    # and absorbs over distance; the rasteriser and Lumen keep the remake's
    # unrefracted blend (IOR 1, the original opacity).
    m.set_editor_property("refraction_method", unreal.RefractionMode.RM_INDEX_OF_REFRACTION)
    opacity_switch = MEL.create_material_expression(m, unreal.MaterialExpressionPathTracingQualitySwitch, -150, 2300)
    MEL.connect_material_expressions(surface, "Op", opacity_switch, "Normal")
    MEL.connect_material_expressions(surface, "PtOp", opacity_switch, "PathTraced")
    # CL-136: the view's far plane cut a flat sea in a straight line through the exponential fog's last 20 %;
    # the water reaches the fog colour first (the remake's linear fog ends at the far plane).
    rim_surface = custom_node(m, """
float c = Far > 0.0 ? max(Cover, smoothstep(0.7 * Far, 0.96 * Far, Depth)) : Cover;
Opacity = lerp(Alpha, 1.0, c) * Fade;
Emission = lerp(Lit, Fog, c);
return Body * (1.0 - c);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Body": (surface, ""), "Lit": (emissive_clamp, ""), "Alpha": (opacity_switch, ""), "Cover": (border, "Coverage"),
        "Fog": (vector_param(m, "WaterRimFog", -1300, 4100), "RGB"), "Fade": (border, "EdgeFade"),
        "Far": (scalar("WaterFarPlane", 0.0, 4200), ""),
        "Depth": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -1300, 4300), "")},
        150, 2350, "EI fogged water surface", ("Opacity", ("Emission", unreal.CustomMaterialOutputType.CMOT_FLOAT3)))
    MEL.connect_material_property(rim_surface, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(rim_surface, "Emission", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(rim_surface, "Opacity", unreal.MaterialProperty.MP_OPACITY)
    ior_switch = MEL.create_material_expression(m, unreal.MaterialExpressionPathTracingQualitySwitch, -150, 2450)
    MEL.connect_material_expressions(constant(m, 1.0, -300, 2450), "", ior_switch, "Normal")
    MEL.connect_material_expressions(constant(m, 1.333, -300, 2520), "", ior_switch, "PathTraced")
    rim_medium = custom_node(m, """
float f = Fade * Shore;
Transmittance = lerp(float3(1, 1, 1), Tr, f);
return lerp(1.0, IOR, f);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "IOR": (ior_switch, ""), "Tr": (surface, "Tr"), "Fade": (border, "EdgeFade"), "Shore": (shore, "")},
        150, 2600, "EI water medium at the map rim", (("Transmittance", unreal.CustomMaterialOutputType.CMOT_FLOAT3),))
    MEL.connect_material_property(rim_medium, "", unreal.MaterialProperty.MP_REFRACTION)
    medium = MEL.create_material_expression(m, unreal.MaterialExpressionAbsorptionMediumMaterialOutput, 400, 2600)
    MEL.connect_material_expressions(rim_medium, "Transmittance", medium, "TransmittanceColor")
    return m


# gfx_sky (sky.gd SHADER, the fancy branch): the sun disc by day, the stars
# and the moon (at the light, the remake's moonlight) by night, added to the
# dome's display colour, then a lightning strike's flash (Flash, the soft flash's
# sky brighten) mixes it to the clouds' flash colour. Dir: the view ray; ToSun: towards the light (Unreal
# axes). The stars' hash and twinkle follow the remake's stars().
CLOUD_SHEET_DENSITY_HLSL = """
float coarse = Texture2DSampleLevel(SheetNoise, SheetNoiseSampler, sp / 384.0 + float2(PhaseX, PhaseZ), 2.0).a;
float detail = Texture2DSampleLevel(SheetNoise, SheetNoiseSampler, float2(sp.y, -sp.x) / 128.0 + float2(DetailX, DetailZ), 1.0).a;
float density = smoothstep(SheetThreshold - 0.14, SheetThreshold + 0.14, coarse * 0.75 + detail * 0.25);
"""


# gfx_clouds Moving layer (clouds.gd ei_cloud_sky): the world-space sheet 160 m up,
# two scrolling noise layers, fading out toward the horizon.
SKY_SHEET_HLSL = """
if (SheetOn > 0.5) {
	float3 ray = normalize(Dir);
	float3 eye = Cam / 100.0;
	if (ray.z > 0.03 && eye.z < 160.0) {
		float2 sp = eye.xy + ray.xy * max(160.0 - eye.z, 0.0) / max(ray.z, 0.08);
""" + CLOUD_SHEET_DENSITY_HLSL + """
		float3 cloud = clamp(Amb * 0.65 + SunCol.rgb * 0.45, float3(0.08, 0.10, 0.14), float3(0.94, 0.94, 0.94));
		col = lerp(col, cloud, density * smoothstep(0.03, 0.2, ray.z) * 0.82);
	}
}
"""


SKY_EXTRAS_HLSL = """
float3 col = Col;
""" + SKY_SHEET_HLSL + """
if (Fancy < 0.5) {
	return col;
}
float3 d = normalize(Dir);
float mu = dot(d, normalize(ToSun));
float up = smoothstep(-0.02, 0.03, d.z);
const float3 FlashCol = float3(0.78, 0.82, 0.9);  // a lightning strike lights the clouds
if (Night < 0.5) {
	return lerp(col + SunCol * smoothstep(0.99965, 0.9999, mu) * 4.0 * up, FlashCol, Flash);
}
float3 g = float3(d.x, d.z, -d.y);  // the remake hashes its own (y up) ray
float3 p = g * 130.0;
float3 c = floor(p);
float hs[4];
float offs[4] = {0.0, 7.1, 3.7, 1.3};
for (int k = 0; k < 4; ++k) {
	float3 q = frac((c + offs[k]) * 0.1031);
	q += dot(q, q.zyx + 31.32);
	hs[k] = frac((q.x + q.y) * q.z);
}
float h = hs[0];
if (h >= 0.988) {
	float3 f = frac(p) - 0.5;
	float3 o = float3(hs[1], hs[2], hs[3]) - 0.5;
	float r = length(f - o * 0.6);
	float b = smoothstep(0.18, 0.0, r) * (0.4 + 0.6 * frac(h * 397.0));
	b *= 0.65 + 0.35 * sin(T * (1.5 + 3.0 * frac(h * 91.0)) + h * 60.0);
	float3 star = lerp(float3(0.75, 0.82, 1.0), float3(1.0, 0.9, 0.75), frac(h * 53.0)) * b * 3.0;
	col += star * up * (1.0 - smoothstep(0.0, 0.4, dot(col, float3(0.33, 0.33, 0.33))));
}
return lerp(col + float3(0.95, 0.97, 1.0) * smoothstep(0.99955, 0.99975, mu) * 1.4 * up, FlashCol, Flash);
"""


# Inserted by prepare_render_patch.py into create_assets.py; uses its helpers.
ARENA_SURROUND_HLSL = """
float size=max(AtlasSize,1.0), tile=max(TileSize,16.0);
// Original sampler2DArray slice0 in the existing vertically packed atlas.
// Godot worldXZ maps to native worldXY; both have the mirrored ground Y.
float2 p=P.xy/100.0;
float2 uv=(float2(8.0,size-tile+8.0)+frac(p*0.5)*(tile-16.0))/size;
uv.y/=max(AtlasCount,1.0);
float3 c=Texture2DSample(Tex,TexSampler,uv).rgb;
float n=Texture2DSample(Macro,MacroSampler,p*0.035).r;
c=lerp(float3(0.83,0.89,0.95),c*float3(0.88,0.94,1.0),0.20);
return c*(0.94+0.10*n);
"""


def arena_surround():
    # ArenaSnowSurround.SOURCE: source snow tile0, exact winter tint/macro;
    # receives the same calibrated native scene light as the courtyard.
    # It has no RVT output or scene-collision/marks input.
    m = fresh_material("M_EIArenaSurround")
    m.set_editor_property("two_sided", True)
    tex = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -700, 0)
    tex.set_editor_property("parameter_name", "Tex")
    tex.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
    def scalar(name, value, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -700, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node
    colour = custom_node(m, ARENA_SURROUND_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Tex": (tex, ""), "Macro": (noise_texture(m, "Macro", -700, 200), ""),
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -700, 300), ""),
        "AtlasSize": (scalar("AtlasSize", 512.0, 400), ""),
        "TileSize": (scalar("TileSize", 64.0, 500), ""),
        "AtlasCount": (scalar("AtlasCount", 1.0, 600), "")}, -100, 0, "Exact ArenaSnowSurround tile0/winter macro")
    MEL.connect_material_property(colour, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(constant(m, 1.0, -100, 250), "", unreal.MaterialProperty.MP_ROUGHNESS)
    return m


def cloud_sheet_shadow():
    # gfx_cloud_shadows on the Moving layer (clouds.gd ei_cloud_sun): the sun's light
    # function samples the sheet along the ray to the sun.
    m = fresh_material("M_EICloudSheetShadow")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_LIGHT_FUNCTION)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)

    def param(cls, name, value, y):
        node = MEL.create_material_expression(m, cls, -650, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node

    scalar = unreal.MaterialExpressionScalarParameter
    land_sun = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -650, 700)
    land_sun.set_editor_property("parameter_name", "LandSun")
    land_sun.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    land_sun.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    shade = custom_node(m, """
// CL-708: local shadow rays still see terrain when sun visibility comes from the field.
// LandSun.g is the height in metres. Avoid both endpoints and bias for half-float heights.
if (LocalLamp.w > 0.5) {
    float3 delta = LocalLamp.xyz - P;
    int steps = clamp((int)ceil(length(delta.xy) / 50.0), 2, 64);
    [loop] for (int i = 1; i < steps; ++i) {
        float3 q = P + delta * ((float)i / steps);
        float2 grid = float2(q.x - LandSunSize.z, LandSunSize.w - q.y) / 100.0;
        if (all(grid >= 0.0) && all(grid <= LandSunSize.xy - 1.0)) {
            float h = LandSun.SampleLevel(LandSunSampler, (grid + 0.5) / LandSunSize.xy, 0.0).g;
            if (h > q.z / 100.0 + 0.08) return 0.0;
        }
    }
    return 1.0;
}
float3 eye = P / 100.0;
float3 sun = normalize(ToSun);
// ei::gfx::landSunVisibility: the land's own shadow, interpolated per grid vertex. It holds for
// what stands on the land, and fades out for what rises well above it.
float land = 1.0;
if (LandSunSize.x > 0.5) {
	float2 e = float2(P.x - LandSunSize.z, LandSunSize.w - P.y) / 100.0;
	float2 f = LandSun.SampleLevel(LandSunSampler, (e + 0.5) / LandSunSize.xy, 0.0).rg;
	land = lerp(f.r, 1.0, smoothstep(3.0, 8.0, eye.z - f.g));
}
if (SheetOn < 0.5 || SheetShadow <= 0.0 || sun.z < 0.12 || eye.z >= 160.0) {
	return land;
}
float2 sp = eye.xy + sun.xy * max(160.0 - eye.z, 0.0) / max(sun.z, 0.18);
""" + CLOUD_SHEET_DENSITY_HLSL + """
return land * (1.0 - density * SheetShadow);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -650, 0), ""),
        "ToSun": (param(unreal.MaterialExpressionVectorParameter, "ToSun", unreal.LinearColor(0, 0, 1, 0), 100), "RGB"),
        "SheetNoise": (noise_texture(m, "SheetNoise", -650, 200), ""),
        "SheetOn": (param(scalar, "SheetOn", 1.0, 300), ""),
        "LandSun": (land_sun, ""), "LandSunSize": (param(unreal.MaterialExpressionVectorParameter, "LandSunSize", unreal.LinearColor(0, 0, 0, 0), 650), "RGBA"),
        "LocalLamp": (param(unreal.MaterialExpressionVectorParameter, "LocalLamp", unreal.LinearColor(0, 0, 0, 0), 800), "RGBA"),
        "SheetShadow": (param(scalar, "SheetShadow", 0.0, 350), ""),
        "SheetThreshold": (param(scalar, "SheetThreshold", 1.0, 400), ""),
        "PhaseX": (param(scalar, "PhaseX", 0.0, 450), ""),
        "PhaseZ": (param(scalar, "PhaseZ", 0.0, 500), ""),
        "DetailX": (param(scalar, "DetailX", 0.0, 550), ""),
        "DetailZ": (param(scalar, "DetailZ", 0.0, 600), "")}, -300, 0, "EI cloud sheet shadow")
    MEL.connect_material_property(shade, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


def sky():
    # The original sky dome (sky.gd SHADER): unlit, drawn as the sky (the
    # real-time sky light captures it). The 2000 renderer mixes in sRGB values:
    # c = Sky00 x Ambient + vertex rgb (the sun's specular), then the vertex
    # alpha (fog factor) blends from SkyCol to c; only the result goes to linear.
    m = fresh_material("M_EISky")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("is_sky", True)
    tex = texture_sample(m, -1100, 0)
    to_srgb = MEL.create_material_expression(m, unreal.MaterialExpressionPower, -850, 0)
    to_srgb.set_editor_property("const_exponent", 1.0 / 2.2)
    MEL.connect_material_expressions(tex, "RGB", to_srgb, "Base")
    ambient = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1100, 250)
    ambient.set_editor_property("parameter_name", "Ambient")
    ambient.set_editor_property("default_value", unreal.LinearColor(0.5, 0.5, 0.5, 1))
    lit = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -650, 0)
    MEL.connect_material_expressions(to_srgb, "", lit, "A")
    MEL.connect_material_expressions(ambient, "RGB", lit, "B")
    vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -1100, 450)
    spec = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, -450, 0)
    MEL.connect_material_expressions(lit, "", spec, "A")
    MEL.connect_material_expressions(vc, "", spec, "B")
    sky_col = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -650, 300)
    sky_col.set_editor_property("parameter_name", "SkyCol")
    sky_col.set_editor_property("default_value", unreal.LinearColor(0.18, 0.71, 0.85, 1))
    mix = MEL.create_material_expression(m, unreal.MaterialExpressionLinearInterpolate, -250, 0)
    MEL.connect_material_expressions(sky_col, "RGB", mix, "A")
    MEL.connect_material_expressions(spec, "", mix, "B")
    MEL.connect_material_expressions(vc, "A", mix, "Alpha")
    def sky_param(cls, name, value, y):
        node = MEL.create_material_expression(m, cls, -650, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node

    view = MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -650, 500)
    ray = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -450, 500)
    MEL.connect_material_expressions(view, "", ray, "A")
    MEL.connect_material_expressions(constant(m, -1.0, -650, 580), "", ray, "B")
    extras_in = {"Col": mix, "Dir": ray,
                 "ToSun": sky_param(unreal.MaterialExpressionVectorParameter, "ToSun", unreal.LinearColor(0, 0, 1, 0), 650),
                 "SunCol": sky_param(unreal.MaterialExpressionVectorParameter, "SunCol", unreal.LinearColor(1, 1, 1, 0), 750),
                 "Night": sky_param(unreal.MaterialExpressionScalarParameter, "Night", 0.0, 850),
                 "Fancy": sky_param(unreal.MaterialExpressionScalarParameter, "Fancy", 0.0, 950),
                 "T": MEL.create_material_expression(m, unreal.MaterialExpressionTime, -650, 1050),
                 "Flash": sky_param(unreal.MaterialExpressionScalarParameter, "Flash", 0.0, 1150),
                 "Amb": ambient,
                 "Cam": MEL.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -650, 1300),
                 "SheetNoise": noise_texture(m, "SheetNoise", -650, 1350),
                 "SheetOn": sky_param(unreal.MaterialExpressionScalarParameter, "SheetOn", 0.0, 1400),
                 "SheetThreshold": sky_param(unreal.MaterialExpressionScalarParameter, "SheetThreshold", 1.0, 1450),
                 "PhaseX": sky_param(unreal.MaterialExpressionScalarParameter, "PhaseX", 0.0, 1500),
                 "PhaseZ": sky_param(unreal.MaterialExpressionScalarParameter, "PhaseZ", 0.0, 1550),
                 "DetailX": sky_param(unreal.MaterialExpressionScalarParameter, "DetailX", 0.0, 1600),
                 "DetailZ": sky_param(unreal.MaterialExpressionScalarParameter, "DetailZ", 0.0, 1650)}
    extras = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, -200, 300)
    extras.set_editor_property("code", SKY_EXTRAS_HLSL)
    extras.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    extras.set_editor_property("description", "EI sky extras")
    pins = []
    for k in extras_in:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", k)
        pins.append(pin)
    extras.set_editor_property("inputs", pins)
    for k, node in extras_in.items():
        out_pin = "RGB" if isinstance(node, unreal.MaterialExpressionVectorParameter) else ""
        MEL.connect_material_expressions(node, out_pin, extras, k)
    to_linear = MEL.create_material_expression(m, unreal.MaterialExpressionPower, -50, 0)
    to_linear.set_editor_property("const_exponent", 2.2)
    flat = sky_param(unreal.MaterialExpressionScalarParameter, "FlatBackground", 0.0, 1250)
    shown = MEL.create_material_expression(m, unreal.MaterialExpressionLinearInterpolate, -100, 100)
    MEL.connect_material_expressions(extras, "", shown, "A")
    MEL.connect_material_expressions(sky_col, "RGB", shown, "B")
    MEL.connect_material_expressions(flat, "", shown, "Alpha")
    MEL.connect_material_expressions(shown, "", to_linear, "Base")
    brightness = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -50, 250)
    brightness.set_editor_property("parameter_name", "Brightness")
    brightness.set_editor_property("default_value", 1.0)
    out = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, 150, 0)
    MEL.connect_material_expressions(to_linear, "", out, "A")
    MEL.connect_material_expressions(brightness, "", out, "B")
    # The sky light's capture (a reflection-capture view) sees the remake's
    # flat [ambient] instead (CaptureCol, radiance; AEISkyDome::SetCaptureColour).
    capture = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, 150, 250)
    capture.set_editor_property("parameter_name", "CaptureCol")
    capture.set_editor_property("default_value", unreal.LinearColor(0.2, 0.2, 0.2, 1))
    switch = MEL.create_material_expression(m, unreal.MaterialExpressionReflectionCapturePassSwitch, 350, 0)
    MEL.connect_material_expressions(out, "", switch, "Default")
    MEL.connect_material_expressions(capture, "RGB", switch, "Reflection")
    MEL.connect_material_property(switch, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


# Remake option path_through (ParticleFx THROUGH_TYPES): no depth test; where
# the opaque scene covers the quad its alpha keeps THROUGH_ALPHA (0.6).
PARTICLE_THROUGH_HLSL = """
float a = saturate(A);
return Pixel > Scene + 1.0 ? a * 0.6 : a;
"""

PARTICLE_SOFT_HLSL = """
if (Range <= 0.0) return saturate(A);
float s = saturate((Scene - Pixel) / Range);
return saturate(A * s * s * (3.0 - 2.0 * s));
"""


def particle(name, additive, through=False):
    # The original particle quads (particle.gdshader): unlit, no depth write,
    # one instanced quad per particle. Per-instance custom data: 0-3 the 4x4
    # atlas cell (u0, v_top, u1, v_bottom), 4-7 the particle's RGBA colour,
    # 8 the soft fade range in cm (ei::fx::softRange; 0 none).
    m = fresh_material(name)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE if additive else unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    if through:
        # The path dots and target marks over everything (render priority + 2).
        m.set_editor_property("disable_depth_test", True)
    data = []
    for i in range(9):
        d = MEL.create_material_expression(m, unreal.MaterialExpressionPerInstanceCustomData, -1400, -300 + i * 110)
        d.set_editor_property("data_index", i)
        data.append(d)

    def append(a, b, x, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionAppendVector, x, y)
        MEL.connect_material_expressions(a, "", node, "A")
        MEL.connect_material_expressions(b, "", node, "B")
        return node

    lo = append(data[0], data[1], -1150, -300)
    hi = append(data[2], data[3], -1150, -150)
    uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1150, 0)
    cell = MEL.create_material_expression(m, unreal.MaterialExpressionLinearInterpolate, -950, -200)
    MEL.connect_material_expressions(lo, "", cell, "A")
    MEL.connect_material_expressions(hi, "", cell, "B")
    MEL.connect_material_expressions(uv, "", cell, "Alpha")
    tex = texture_sample(m, -750, -200)
    MEL.connect_material_expressions(cell, "", tex, "UVs")
    rgb = append(append(data[4], data[5], -1150, 200), data[6], -950, 200)
    brightness = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -750, 150)
    brightness.set_editor_property("parameter_name", "Brightness")
    brightness.set_editor_property("default_value", 1.0)
    tint = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -550, 150)
    MEL.connect_material_expressions(rgb, "", tint, "A")
    MEL.connect_material_expressions(brightness, "", tint, "B")
    colour = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -350, -200)
    MEL.connect_material_expressions(tex, "RGB", colour, "A")
    MEL.connect_material_expressions(tint, "", colour, "B")
    raw_alpha = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -550, 0)
    MEL.connect_material_expressions(tex, "A", raw_alpha, "A")
    MEL.connect_material_expressions(data[7], "", raw_alpha, "B")
    # gfx_soft_particles (particle.gdshader): a smoothstep of the scene's
    # depth behind the quad over the particle's range (custom data 8, cm).
    if through:
        alpha = custom_node(m, PARTICLE_THROUGH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
            "A": (raw_alpha, ""),
            "Scene": (MEL.create_material_expression(m, unreal.MaterialExpressionSceneDepth, -700, 150), ""),
            "Pixel": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -700, 250), "")}, -350, 0, "EI through particle")
    else:
        alpha = custom_node(m, PARTICLE_SOFT_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
            "A": (raw_alpha, ""), "Range": (data[8], ""),
            "Scene": (MEL.create_material_expression(m, unreal.MaterialExpressionSceneDepth, -700, 150), ""),
            "Pixel": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -700, 250), "")}, -350, 0, "EI soft particle")
    if additive:
        # D3D SRCALPHA / ONE: the colour weighted by its alpha, added.
        weighted = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -150, -200)
        MEL.connect_material_expressions(colour, "", weighted, "A")
        MEL.connect_material_expressions(alpha, "", weighted, "B")
        MEL.connect_material_property(weighted, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    else:
        MEL.connect_material_property(colour, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        MEL.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)
    return m


ARENA_FIGURE_LIGHT_HLSL = """
// Paperdoll / ArenaCommanderPortrait: their own world's light, a key and a flat fill, on either side.
float3 n = normalize(N) * (Sign < 0.0 ? -1.0 : 1.0);
return Ambient + Key * saturate(dot(n, normalize(L)));
"""

ARENA_FIGURE_FACE_HLSL = """
// ArenaCommanderPortrait: expression_weights blends the smile (x) and the frown (y) over the face.
return lerp(lerp(Base, Smile, saturate(Weights.x)), Frown, saturate(Weights.y));
"""

DEPLOY_FLAME_HLSL = """
// DeploymentFire._rooted_shader: the native atlas tapered into a tongue with its foot on the snow.
float y = 1.0 - UV.y;
float tip = 0.82 + 0.10 * sin(Phase + Time * 2.4);
float bend = sin(Phase + y * 4.0 - Time * 2.0) * y * 0.09;
float width = 0.50 * pow(max(0.0, 1.0 - y / tip), 0.65);
float d = abs(UV.x - 0.5 - bend);
float a = 1.0 - smoothstep(max(0.0, width - 0.05), width + 0.025, d);
return a * (1.0 - smoothstep(tip - 0.08, tip, y));
"""


def arena_figure(name, ghost):
    # A figure lit as Paperdoll and ArenaCommanderPortrait light theirs, whatever the world's
    # lights are. Unlit shading: the scene capture's alpha is 1 - coverage (M_EIPortrait).
    # ghost: ArenaField.select_creature's model, transparency 0.55 (Opacity), no alpha-test edge.
    m = fresh_material(name)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    if ghost:
        m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    else:
        m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
        m.set_editor_property("opacity_mask_clip_value", 0.5)

    def fetch(parameter, x, y):
        tex = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, x, y)
        tex.set_editor_property("parameter_name", parameter)
        tex.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
        sharp = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, x, y + 120)
        sharp.set_editor_property("parameter_name", "Sharp")
        sharp.set_editor_property("default_value", 0.0)
        return custom_node(m, FIGURE_FETCH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
            "Tex": (tex, ""), "Sharp": (sharp, ""),
            "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, x, y + 220), "")}, x + 200, y, "EI figure fetch")

    base = fetch("Tex", -1600, 0)
    if ghost:
        face = base
    else:
        weights = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1400, 1000)
        weights.set_editor_property("parameter_name", "Weights")
        weights.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
        face = custom_node(m, ARENA_FIGURE_FACE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
            "Base": (base, ""), "Smile": (fetch("Smile", -1600, 350), ""), "Frown": (fetch("Frown", -1600, 700), ""),
            "Weights": (weights, "")}, -1100, 300, "EI bust expression")
    rgb = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -850, 0)
    for channel, on in (("r", True), ("g", True), ("b", True), ("a", False)):
        rgb.set_editor_property(channel, on)
    MEL.connect_material_expressions(face, "", rgb, "")
    coverage = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -850, 120)
    for channel, on in (("r", False), ("g", False), ("b", False), ("a", True)):
        coverage.set_editor_property(channel, on)
    MEL.connect_material_expressions(face, "", coverage, "")

    def vector(name_, value, x, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, x, y)
        node.set_editor_property("parameter_name", name_)
        node.set_editor_property("default_value", unreal.LinearColor(*value, 1))
        return node

    tint = vector("Tint", (1, 1, 1), -850, 240)
    ambient = vector("Ambient", (1, 1, 1), -850, 400)
    key = vector("Key", (0, 0, 0), -850, 560)
    light = vector("L", (0, 1, 0), -850, 720)
    lit = custom_node(m, ARENA_FIGURE_LIGHT_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "N": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -650, 900), ""),
        "Sign": (MEL.create_material_expression(m, unreal.MaterialExpressionTwoSidedSign, -650, 1000), ""),
        "Ambient": (ambient, ""), "Key": (key, ""), "L": (light, "")}, -500, 500, "EI arena figure light")
    a = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -300, 0)
    MEL.connect_material_expressions(rgb, "", a, "A")
    MEL.connect_material_expressions(tint, "RGB", a, "B")
    b = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -150, 0)
    MEL.connect_material_expressions(a, "", b, "A")
    MEL.connect_material_expressions(lit, "", b, "B")
    MEL.connect_material_property(b, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    if ghost:
        opacity = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, 200)
        opacity.set_editor_property("parameter_name", "Opacity")
        opacity.set_editor_property("default_value", 0.45)
        o = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -150, 200)
        MEL.connect_material_expressions(coverage, "", o, "A")
        MEL.connect_material_expressions(opacity, "", o, "B")
        MEL.connect_material_property(o, "", unreal.MaterialProperty.MP_OPACITY)
    else:
        MEL.connect_material_property(coverage, "", unreal.MaterialProperty.MP_OPACITY_MASK)
    return m


def deploy_flame():
    # DeploymentFire: blend_mix, not the atlas' usual add, so the fire keeps its colour on bright
    # snow; boost 0.5; a tongue in each upright quad. Custom data as M_EIParticle, 8 the soft range
    # and 9 the tongue's phase (centre.x * 3.7 + centre.z * 7.1).
    m = fresh_material("M_EIDeployFlame")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    data = []
    for i in range(10):
        d = MEL.create_material_expression(m, unreal.MaterialExpressionPerInstanceCustomData, -1400, -300 + i * 110)
        d.set_editor_property("data_index", i)
        data.append(d)

    def append(a, b, x, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionAppendVector, x, y)
        MEL.connect_material_expressions(a, "", node, "A")
        MEL.connect_material_expressions(b, "", node, "B")
        return node

    lo = append(data[0], data[1], -1150, -300)
    hi = append(data[2], data[3], -1150, -150)
    uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1150, 0)
    cell = MEL.create_material_expression(m, unreal.MaterialExpressionLinearInterpolate, -950, -200)
    MEL.connect_material_expressions(lo, "", cell, "A")
    MEL.connect_material_expressions(hi, "", cell, "B")
    MEL.connect_material_expressions(uv, "", cell, "Alpha")
    tex = texture_sample(m, -750, -200)
    MEL.connect_material_expressions(cell, "", tex, "UVs")
    rgb = append(append(data[4], data[5], -1150, 200), data[6], -950, 200)
    boost = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -750, 150)
    boost.set_editor_property("parameter_name", "Brightness")
    boost.set_editor_property("default_value", 0.5)
    tint = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -550, 150)
    MEL.connect_material_expressions(rgb, "", tint, "A")
    MEL.connect_material_expressions(boost, "", tint, "B")
    colour = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -350, -200)
    MEL.connect_material_expressions(tex, "RGB", colour, "A")
    MEL.connect_material_expressions(tint, "", colour, "B")
    MEL.connect_material_property(colour, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    tongue = custom_node(m, DEPLOY_FLAME_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -800, 300), ""),
        "Phase": (data[9], ""), "Time": (MEL.create_material_expression(m, unreal.MaterialExpressionTime, -800, 400), "")}, -600, 300, "EI deployment flame")
    raw = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -500, 100)
    MEL.connect_material_expressions(tex, "A", raw, "A")
    MEL.connect_material_expressions(data[7], "", raw, "B")
    shaped = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -350, 100)
    MEL.connect_material_expressions(raw, "", shaped, "A")
    MEL.connect_material_expressions(tongue, "", shaped, "B")
    alpha = custom_node(m, PARTICLE_SOFT_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "A": (shaped, ""), "Range": (data[8], ""),
        "Scene": (MEL.create_material_expression(m, unreal.MaterialExpressionSceneDepth, -350, 250), ""),
        "Pixel": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -350, 350), "")}, -150, 100, "EI soft particle")
    MEL.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)
    return m


def arena_ui_materials():
    for m in (arena_figure("M_EIFigureSlot", False), arena_figure("M_EIFigureGhost", True), deploy_flame(), portrait()):
        MEL.recompile_material(m)
        ASSETS.save_loaded_asset(m)
        unreal.log(f"EI_ASSETS created {m.get_path_name()}")


# Arena shop cards add a soft glow to the coverage of their captured figure.
# Party faces, inventory items and the other portrait callers leave Glow.a at zero.
PORTRAIT_GLOW_HLSL = """
OutOpacity = Coverage;
[branch] if (Glow.a <= 0.0 || Coverage >= 1.0) return Shown;
float pulse = Glow.a > 0.5 ? 0.65 + 0.35 * sin(Time * 4.0) : 1.0;
float2 stepUV = PixelSize.xy * (Glow.a > 0.5 ? 4.0 : 1.5);
float halo = 0.0;
[unroll] for (int i = 0; i < 12; ++i) {
    float angle = float(i) * (6.2831853 / 12.0);
    float2 offset = float2(cos(angle), sin(angle)) * stepUV;
    halo += 1.0 - Texture2DSample(Source, SourceSampler, saturate(UV + offset)).a;
    halo += 1.0 - Texture2DSample(Source, SourceSampler, saturate(UV + offset * 0.5)).a;
}
float edge = saturate(halo / 12.0) * (1.0 - Coverage) * Glow.a * pulse;
OutOpacity = Coverage + edge;
return (Shown * Coverage + Glow.rgb * edge) / max(OutOpacity, 0.001);
"""


def portrait():
    # PartyFaces' faces (ui/portrait.gd): a face's scene capture (SceneColorHDR:
    # the unlit face in RGB, the inverse of its coverage in A) drawn on the HUD
    # canvas, so only the face covers the cell. The capture is linear and the
    # canvas writes display values: encoded to sRGB, the face shows its
    # texture's colours as the remake's unshaded portrait does.
    m = fresh_material("M_EIPortrait")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_UI)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    source = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -800, 0)
    source.set_editor_property("parameter_name", "Tex")
    source.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
    tex = MEL.create_material_expression(m, unreal.MaterialExpressionTextureSample, -600, 0)
    MEL.connect_material_expressions(source, "", tex, "Tex")
    to_srgb = MEL.create_material_expression(m, unreal.MaterialExpressionPower, -300, 0)
    to_srgb.set_editor_property("const_exponent", 1.0 / 2.2)
    MEL.connect_material_expressions(tex, "RGB", to_srgb, "Base")
    # ItemView.add_color: the active weapon's 40 / 255 added to its pixels.
    add = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, -150)
    add.set_editor_property("parameter_name", "Add")
    add.set_editor_property("default_value", 0.0)
    # ItemView.add_color as a colour: the camp's enchanted pulse.
    add_color = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -300, -300)
    add_color.set_editor_property("parameter_name", "AddColor")
    add_color.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    added = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, -150, -200)
    MEL.connect_material_expressions(add, "", added, "A")
    MEL.connect_material_expressions(add_color, "RGB", added, "B")
    # UnitPanel's figure is modulated 0.5 outside the general view.
    shade = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -300, 75)
    shade.set_editor_property("parameter_name", "Shade")
    shade.set_editor_property("default_value", 1.0)
    shaded = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -200, 0)
    MEL.connect_material_expressions(to_srgb, "", shaded, "A")
    MEL.connect_material_expressions(shade, "", shaded, "B")
    shown = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, -100, 0)
    MEL.connect_material_expressions(shaded, "", shown, "A")
    MEL.connect_material_expressions(added, "", shown, "B")
    coverage = MEL.create_material_expression(m, unreal.MaterialExpressionOneMinus, -300, 150)
    MEL.connect_material_expressions(tex, "A", coverage, "")
    glow = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -300, 300)
    glow.set_editor_property("parameter_name", "OfferGlow")
    glow.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    pixel = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -300, 450)
    pixel.set_editor_property("parameter_name", "OfferGlowPixelSize")
    uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -300, 600)
    time = MEL.create_material_expression(m, unreal.MaterialExpressionTime, -300, 700)
    effect = custom_node(m, PORTRAIT_GLOW_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Source": (source, ""), "UV": (uv, ""), "Shown": (shown, ""), "Coverage": (coverage, ""),
        "Glow": (glow, "RGBA"), "PixelSize": (pixel, "RGB"), "Time": (time, ""),
    }, 200, 100, "Arena upgrade glow", ("OutOpacity",))
    MEL.connect_material_property(effect, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(effect, "OutOpacity", unreal.MaterialProperty.MP_OPACITY)
    return m


# The ground marks' cell (ground_marks.gd _cell): the decal's 0..1 UV turned
# Turn x 90 degrees clockwise about the centre, then into the atlas cell
# Cell = (u0, v0, size) of the mark's texture.
MARK_UV_HLSL = """
float2 c = UV - 0.5;
int t = int(Turn + 0.5) & 3;
float2 r = t == 1 ? float2(c.y, -c.x) : t == 2 ? float2(-c.x, -c.y) : t == 3 ? float2(-c.y, c.x) : c;
return Cell.xy + (r + 0.5) * Cell.zw;  // the cell: (u0, v0, width, height)
"""


def decal():
    # The original's ground marks (blood, footprints, scorches) as deferred
    # decals: the cell's colour, its alpha x the mark's opacity.
    m = fresh_material("M_EIDecal")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_DEFERRED_DECAL)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)  # the decal's translucent blend
    uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1100, 0)
    cell = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1100, 150)
    cell.set_editor_property("parameter_name", "Cell")
    cell.set_editor_property("default_value", unreal.LinearColor(0, 0, 1, 1))
    # The parameter's default pin is its RGB: append A for the cell's height.
    cell_rgb = MEL.create_material_expression(m, unreal.MaterialExpressionAppendVector, -900, 150)
    MEL.connect_material_expressions(cell, "", cell_rgb, "A")
    MEL.connect_material_expressions(cell, "A", cell_rgb, "B")
    turn = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1100, 300)
    turn.set_editor_property("parameter_name", "Turn")
    turn.set_editor_property("default_value", 0.0)
    custom = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, -700, 100)
    custom.set_editor_property("code", MARK_UV_HLSL)
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    custom.set_editor_property("description", "EI mark cell")
    pins = []
    for k in ("UV", "Cell", "Turn"):
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", k)
        pins.append(pin)
    custom.set_editor_property("inputs", pins)
    MEL.connect_material_expressions(uv, "", custom, "UV")
    MEL.connect_material_expressions(cell_rgb, "", custom, "Cell")
    MEL.connect_material_expressions(turn, "", custom, "Turn")
    tex = texture_sample(m, -450, 100)
    MEL.connect_material_expressions(custom, "", tex, "UVs")
    MEL.connect_material_property(tex, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
    opacity = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -450, 350)
    opacity.set_editor_property("parameter_name", "Opacity")
    opacity.set_editor_property("default_value", 1.0)
    alpha = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -200, 250)
    MEL.connect_material_expressions(tex, "A", alpha, "A")
    MEL.connect_material_expressions(opacity, "", alpha, "B")
    MEL.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)
    MEL.connect_material_property(constant(m, 1.0, -200, 400), "", unreal.MaterialProperty.MP_ROUGHNESS)
    return m


# The original's rain and snow (rain_snow.gd FxRainSnow, the client's
# "RainSnow"): one triangle per 0.5 m cell of an 81 x 81 grid round the camera,
# placed in the vertex shader. Cell: the vertex's grid offset (UV0), Corner:
# its triangle corner (UV1.x); the drop's EI position follows the original's
# per-cell hash, period and jitter. Rain triangles hang 1 m against the wind;
# snow flakes are a fixed world size facing the camera (RightS / UpS: the
# camera's axes scaled by tan(fov / 2), the original's clip-space offsets).
# Returns the offset from P (Unreal cm); TexUV gets the rainsnow.mmp cell.
RAIN_HLSL = """
int ox = int(round(Cell.x));
int oy = int(round(Cell.y));
int k = int(round(Corner.x));
bool rain = Mode < 1.5;
float tabs[33] = {T0.x, T0.y, T0.z, T1.x, T1.y, T1.z, T2.x, T2.y, T2.z, T3.x, T3.y, T3.z, T4.x, T4.y, T4.z,
	T5.x, T5.y, T5.z, T6.x, T6.y, T6.z, T7.x, T7.y, T7.z, T8.x, T8.y, T8.z, T9.x, T9.y, T9.z, T10.x, T10.y, T10.z};
#define EI_ROUND_EVEN(v) ((floor((v) + 0.5) - (v) == 0.5 && fmod(floor((v) + 0.5), 2.0) != 0.0) ? floor((v) + 0.5) - 1.0 : floor((v) + 0.5))
#define EI_UE(e) (float3((e).x, -(e).y, (e).z) * 100.0)
// AUD-e950d67: in front of the eye and inside the view's tangents (RightS, UpS: the camera axes scaled by them), as a
// projected corner inside the clip box (game.exe 4e4240's vertex flags, rain_snow.gd inside_clip).
#define EI_IN_VIEW_AT(v, d) ((d) > 0.0 && abs(dot(v, RightS)) <= d * dot(RightS, RightS) && abs(dot(v, UpS)) <= d * dot(UpS, UpS))
#define EI_IN_VIEW(p) EI_IN_VIEW_AT((EI_UE(p) - camUE), dot(EI_UE(p) - camUE, Forward))
float vz = Wind.z - (rain ? 0.5 : 0.1);
float f13 = (Cam.z - 40.0) / vz;
int ix = int(EI_ROUND_EVEN((Cam.x - Wind.x * f13) * 2.0)) + ox;
int iy = int(EI_ROUND_EVEN((Cam.y - Wind.y * f13) * 2.0)) + oy;
int tab = int(tabs[(ix * ix + iy) & 31]);
int h = rain ? ((tab + ix * 0xac + iy * 0xd) & 0xffff) : ((tab + ix * -0x7570 + iy * 0x45b3) & 0xffff);
float period = rain ? 200.0 : 1000.0;
float t = float(h) + TNow;
int u = int(EI_ROUND_EVEN(t / period));
bool on = (u & 63) < int(round(Density));
float tt = t - float(u) * period;
float hi = Cam.z + 30.0;
float lo = max(Cam.z - 30.0, 0.0);
float z = tt * vz + 40.0;
if (rain) {
	if (z > hi) { z -= ceil((z - hi) / 60.0) * 60.0; }
	if (z < lo) { z += ceil((lo - z) / 60.0) * 60.0; }
} else if (z < lo || z > hi) {
	on = false;
}
float x = float(((u * -0x3b) & 0xff) - 0x80) * 0.5 * 0.0078125 + tt * Wind.x + float(ix) * 0.5;
float y = float(((u * 0x43) & 0xff) - 0x80) * 0.5 * 0.0078125 + tt * Wind.y + float(iy) * 0.5;
float fr = float(u & 3) * 0.25;
z += float(((u * -0x7f) & 0xff) - 0x80) * 10.0 * 0.0078125;
float3 camUE = EI_UE(Cam);
float3 target = EI_UE(float3(x, y, z));
if (rain) {
	float3 p0 = float3(x, y, z);
	float3 p1 = p0;
	if (abs(oy) < abs(ox)) {
		float s = ox < 0 ? -0.033 : 0.033;
		p0.y += s;
		p1.y -= s;
	} else {
		float s = oy < 1 ? 0.033 : -0.033;
		p0.x += s;
		p1.x -= s;
	}
	float wl = length(float3(Wind.xy, vz));
	float3 p2 = float3(x - Wind.x / wl, y - Wind.y / wl, z + 1.0);
	// The original skips drops nearer than 4 m (view depth), and draws a streak only when its three corners are in
	// view; the GPU's clipping drew a streak leaving the frame cut short along its edge (AUD-e950d67).
	on = on && dot(EI_UE(p0) - camUE, Forward) >= 400.0;
	on = on && EI_IN_VIEW(p0) && EI_IN_VIEW(p1) && EI_IN_VIEW(p2);
	if (k == 2) {
		target = EI_UE(p2);
		TexUV = float2(fr + 0.125, 1.0);
	} else {
		target = EI_UE(k == 0 ? p0 : p1);
		TexUV = float2(fr + (k == 0 ? 0.0 : 0.25), 0.75);
	}
} else {
	float4 c;
	float a;
	int i;
	float sw[5];
	float args[5] = {z, fmod(x + 1000.0, 50.0), z, fmod(y + 1000.0, 50.0), z};
	for (int r = 0; r < 5; ++r) {
		a = args[r];
		i = int(a);
		sw[r] = 0.0;
		if (i >= 0 && i <= 123) {
			float f = a - float(i);
			c = Curves.Load(int3(i, r, 0));
			sw[r] = ((c.w * f + c.z) * f + c.y) * f + c.x;
		}
	}
	target = EI_UE(float3(x + sw[0] + sw[1], y + sw[2] + sw[3], z + sw[4]));
	if (k == 2) {
		target += UpS * (0.2 * 0.7 * 100.0);
		TexUV = float2(fr + 0.125, 0.74);
	} else {
		target += RightS * ((k == 0 ? -0.1 : 0.1) * 100.0) - UpS * (0.2 * 0.3 * 100.0);
		TexUV = float2(fr + (k == 0 ? 0.0 : 0.25), 0.5);
	}
}
// A drop that is off collapses to a point (no area, nothing drawn).
if (!on) {
	target = camUE - Forward * 100000.0;
}
return target - P;
"""


def rain_snow():
    # Unlit, alpha blended, depth tested without depth writes and without fog,
    # like the original's last effects draw.
    m = fresh_material("M_EIRainSnow")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("use_translucency_vertex_fog", False)

    def scalar(name, value, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1500, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node

    def vector(name, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1500, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
        return node

    uv0 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1500, 0)
    uv1 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1500, 100)
    uv1.set_editor_property("coordinate_index", 1)
    corner = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -1300, 100)
    corner.set_editor_property("r", True)
    MEL.connect_material_expressions(uv1, "", corner, "")
    curves = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1500, 200)
    curves.set_editor_property("parameter_name", "Curves")
    curves.set_editor_property("texture", unreal.load_asset(DEFAULT_TEXTURE))
    inputs = {"P": MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1500, 300),
              "Cell": uv0, "Corner": corner, "Curves": curves,
              "Mode": scalar("Mode", 1.0, 400), "Density": scalar("Density", 0.0, 500), "TNow": scalar("TNow", 0.0, 600),
              "Cam": vector("CamEI", 700), "Wind": vector("WindEI", 800), "Forward": vector("Forward", 900),
              "RightS": vector("RightS", 1000), "UpS": vector("UpS", 1100)}
    for i in range(11):
        inputs[f"T{i}"] = vector(f"Tab{i}", 1200 + i * 100)
    custom = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, -900, 600)
    custom.set_editor_property("code", RAIN_HLSL)
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("description", "EI rain and snow")
    pins = []
    for k in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", k)
        pins.append(pin)
    custom.set_editor_property("inputs", pins)
    extra = unreal.CustomOutput()
    extra.set_editor_property("output_name", "TexUV")
    extra.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    custom.set_editor_property("additional_outputs", [extra])
    for k, node in inputs.items():
        MEL.connect_material_expressions(node, "", custom, k)
    MEL.connect_material_property(custom, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    interp = MEL.create_material_expression(m, unreal.MaterialExpressionVertexInterpolator, -600, 0)
    MEL.connect_material_expressions(custom, "TexUV", interp, "VS")
    tex = texture_sample(m, -400, 0)
    MEL.connect_material_expressions(interp, "", tex, "UVs")
    MEL.connect_material_property(tex, "RGB", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(tex, "A", unreal.MaterialProperty.MP_OPACITY)
    return m



# CL-547 gfx_weather_sand (AEISandStorm): the sand storm's streaks. Each quad of the grid is one streak; its seeds
# (UV0 x / y, UV2.x height) place it in a box round Centre (half Box.x wide, Box.z high), drifting along the wind
# (Wind.xy, Wind.z cm/s) in world space and wrapping in the box, so the field stays put as the camera moves. A
# streak whose rank (UV2.y) is not under Strength collapses to a point. It lies along the wind and faces the eye,
# wider far off so it never thins under a pixel. Returns the offset (absolute world cm).
SAND_WPO_HLSL = """
float2 dir = Wind.xy / max(length(Wind.xy), 1e-4);
float span = 2.0 * Box.x;
float rate = 0.75 + 0.5 * frac(Seed.x * 17.31 + Seed.y * 5.13);
float2 xy = (frac((Seed.xy * span + dir * Wind.z * rate * TNow - Centre.xy) / span) - 0.5) * span + Centre.xy;
float z = Centre.z + 20.0 + Seed2.x * Box.z + sin(TNow * 1.7 + Seed.x * 61.0) * 25.0;
float3 at = float3(xy, z);
float on = Seed2.y < Strength ? 1.0 : 0.0;
float3 along = normalize(float3(dir, -0.08));
float3 view = at - Eye;
float d = length(view);
float3 side = cross(along, view / max(d, 1.0));
side = side * rsqrt(max(dot(side, side), 1e-6));
float len = (120.0 + 160.0 * frac(Seed.y * 13.7)) * on;
float width = (4.0 + 0.0025 * d) * on;
float3 w = at + along * len * (Corner.x - 0.5) + side * width * (Corner.y * 2.0 - 1.0);
return w - P;
"""
# The streak's soft body (bright in the middle, gone at its ends and sides), faded at the box's edge and right in
# front of the eye.
SAND_PIXEL_HLSL = """
float across = Corner.y * 2.0 - 1.0;
float m = sin(saturate(Corner.x) * 3.14159) * saturate(1.0 - across * across);
float2 q = (W.xy - Centre.xy) / max(Box.x, 1.0);
float edge = saturate((1.0 - max(abs(q.x), abs(q.y))) * 3.0);
float near = saturate((length(W - Eye) - 150.0) / 300.0);
return saturate(m * edge * near * Opacity);
"""


def sand_streaks():
    # Unlit, alpha blended, depth tested without depth writes; the fog covers far streaks as it covers the land.
    m = fresh_material("M_EISandStreaks")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)

    def scalar(name, value, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1500, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node

    def vector(name, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1500, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
        return node

    def custom(code, inputs, output_type, x, y, description):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, x, y)
        node.set_editor_property("code", code)
        node.set_editor_property("output_type", output_type)
        node.set_editor_property("description", description)
        pins = []
        for k in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", k)
            pins.append(pin)
        node.set_editor_property("inputs", pins)
        for k, source in inputs.items():
            MEL.connect_material_expressions(source, "", node, k)
        return node

    def uv(index, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1500, y)
        node.set_editor_property("coordinate_index", index)
        return node

    centre, eye, wind, box = vector("Centre", 400), vector("Eye", 500), vector("Wind", 600), vector("Box", 700)
    wpo = custom(SAND_WPO_HLSL, {"P": MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1500, 0),
                                 "Seed": uv(0, 100), "Corner": uv(1, 200), "Seed2": uv(2, 300),
                                 "Centre": centre, "Eye": eye, "Wind": wind, "Box": box,
                                 "TNow": scalar("TNow", 0.0, 800), "Strength": scalar("Strength", 0.0, 900)},
                 unreal.CustomMaterialOutputType.CMOT_FLOAT3, -900, 300, "EI sand streaks")
    MEL.connect_material_property(wpo, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    alpha = custom(SAND_PIXEL_HLSL, {"Corner": uv(1, 1100), "W": MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1500, 1200),
                                     "Centre": centre, "Eye": eye, "Box": box, "Opacity": scalar("Opacity", 0.0, 1300)},
                   unreal.CustomMaterialOutputType.CMOT_FLOAT1, -900, 1100, "EI sand streak alpha")
    MEL.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)
    MEL.connect_material_property(vector("Tint", 1400), "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m

# gfx_heat_haze (gfx.gd HAZE_SHADER): an upright quad over a fire that turns
# about its vertical axis to the camera (L: the engine plane's local position,
# 1 m across), 1 x 2 times its scale from the flame up. Returns the offset.
HAZE_WPO_HLSL = """
float3 up = float3(0.0, 0.0, 1.0);
float3 side = cross(up, Cam - Obj);
float3 right = side * rsqrt(max(dot(side, side), 1e-6));
float3 w = Obj + right * (L.x * Width) + up * ((L.y / 100.0 + 0.5) * 200.0 * Width);
return w - P;
"""
# The bend: the scene colour behind it shifted by rising noise, strongest in
# the middle and fading at the edges, flame and top, weaker with distance.
HAZE_PIXEL_HLSL = """
float y = 1.0 - UV.y;
float2 q = float2(UV.x * 0.6, y * 0.8 - Clock * 0.55);
float2 n = float2(Texture2DSample(Noise, NoiseSampler, q).r,
    Texture2DSample(Noise, NoiseSampler, q + float2(0.37, 0.11)).r) - 0.5;
float m = (1.0 - smoothstep(0.15, 0.5, abs(UV.x - 0.5))) * smoothstep(0.0, 0.15, y) * (1.0 - smoothstep(0.45, 1.0, y));
float k = m * 0.02 / max(Dist / 100.0 * 0.08, 1.0);
// HAZE_SHADER shifts SCREEN_UV by n x k x 2. The engine scales a 2D refraction offset by the unscaled view
// width x 0.00023 x the projection's [0][0] and turns its y (DistortionCommon.ush ComputeBufferUVDistortion):
// taken raw, the bend was 0.44 of the remake's at 1920 wide and grew with the resolution (CL-149).
float2 g = n * k * 2.0;
// CL-414: the engine bends only the opaque scene and lays translucent water over it unbent, so a bend that
// reached under the water level pulled the near-black lake bed onto the bank and the open water (black blobs).
// The bend fades where the opaque surface here or at the bent sample lies under the fire's WaterLevel (cm).
float2 vp = SvPositionToViewportUV(Parameters.SvPosition);
float2 vs = saturate(vp + g);
float There = CalcSceneDepth(ViewportUVToBufferUV(vs));
float zPre = DFHackToFloat(ResolvedView.PreViewTranslation).z;
float zHere = mul(float4(GetScreenPositionForProjectionType(ViewportUVToScreenPos(vp), Here), Here, 1.0), ResolvedView.ScreenToTranslatedWorld).z - zPre;
float zThere = mul(float4(GetScreenPositionForProjectionType(ViewportUVToScreenPos(vs), There), There, 1.0), ResolvedView.ScreenToTranslatedWorld).z - zPre;
g *= saturate((min(zHere, zThere) - WaterLevel) / 20.0);
float scale = View.ViewSizeAndInvSize.x * View.ResolutionFractionAndInv.y * 0.00023 * View.ViewToClip[0][0];
return float2(g.x, -g.y) / max(scale, 1e-4);
"""


def heat_haze():
    m = fresh_material("M_EIHeatHaze")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    m.set_editor_property("refraction_method", unreal.RefractionMode.RM_2D_OFFSET)
    m.set_editor_property("refraction_coverage_mode", unreal.RefractionCoverageMode.RCM_COVERAGE_IGNORED)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("use_translucency_vertex_fog", False)

    def custom(code, out_type, inputs, x, y, desc):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionCustom, x, y)
        node.set_editor_property("code", code)
        node.set_editor_property("output_type", out_type)
        node.set_editor_property("description", desc)
        pins = []
        for k in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", k)
            pins.append(pin)
        node.set_editor_property("inputs", pins)
        for k, src in inputs.items():
            MEL.connect_material_expressions(src, "", node, k)
        return node

    width = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, 300)
    width.set_editor_property("parameter_name", "Width")
    width.set_editor_property("default_value", 1.0)
    wpo = custom(HAZE_WPO_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 0),
        "Obj": MEL.create_material_expression(m, unreal.MaterialExpressionObjectPositionWS, -1300, 100),
        "Cam": MEL.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -1300, 200),
        "L": MEL.create_material_expression(m, unreal.MaterialExpressionLocalPosition, -1300, 400),
        "Width": width}, -900, 100, "EI heat haze billboard")
    MEL.connect_material_property(wpo, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    # The two directions use offset samples of the same grayscale tiling noise.
    uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 600)
    clock = MEL.create_material_expression(m, unreal.MaterialExpressionTime, -1300, 700)
    noise = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObject, -900, 600)
    noise.set_editor_property("texture", unreal.load_asset("/Engine/EngineMaterials/Good64x64TilingNoiseHighFreq"))
    noise.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
    dist = MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -900, 800)
    here = MEL.create_material_expression(m, unreal.MaterialExpressionSceneDepth, -900, 900)
    water = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -900, 1000)
    water.set_editor_property("parameter_name", "WaterLevel")
    water.set_editor_property("default_value", -1.0e6)  # no water: the bend is never faded
    bend = custom(HAZE_PIXEL_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT2, {
        "UV": uv, "Noise": noise, "Clock": clock, "Dist": dist, "Here": here, "WaterLevel": water},
        -500, 600, "EI heat haze bend")
    # The refraction pass offsets the scene, so the quad contributes no colour.
    # Its opacity stays zero to keep the flame and smoke visible through it.
    MEL.connect_material_property(bend, "", unreal.MaterialProperty.MP_REFRACTION)
    MEL.connect_material_property(constant(m, 0.0, -500, 800), "", unreal.MaterialProperty.MP_OPACITY)
    return m


# gfx_torch_glow (gfx.gd torch_halo / HALO_SHADER): the soft additive halo
# round a fire light. The engine plane (100 cm, local -50..50) turned to face
# the eye about its centre and scaled to Size metres.
HALO_WPO_HLSL = """
float3 fwd = Cam - Obj;
fwd *= rsqrt(max(dot(fwd, fwd), 1e-6));
float3 up0 = abs(fwd.z) > 0.99 ? float3(1.0, 0.0, 0.0) : float3(0.0, 0.0, 1.0);
float3 right = normalize(cross(up0, fwd));
float3 up = cross(fwd, right);
return Obj + (right * L.x + up * L.y) * Size - P;
"""
# The colour x (1 - r)^1.8 x strength (the CPU folds in the night and the
# flutter), faded within 1.5 m of the geometry behind it.
HALO_PIXEL_HLSL = """
float r = length(UV * 2.0 - 1.0);
float a = pow(max(1.0 - r, 0.0), 1.8);
float soft = saturate((Scene - Pixel) / 150.0);
return Color * (a * Strength * soft);
"""


def halo():
    m = fresh_material("M_EIHalo")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("use_translucency_vertex_fog", False)
    size = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, 300)
    size.set_editor_property("parameter_name", "Size")
    size.set_editor_property("default_value", 2.5)
    wpo = custom_node(m, HALO_WPO_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 0), ""),
        "Obj": (MEL.create_material_expression(m, unreal.MaterialExpressionObjectPositionWS, -1300, 100), ""),
        "Cam": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -1300, 200), ""),
        "L": (MEL.create_material_expression(m, unreal.MaterialExpressionLocalPosition, -1300, 400), ""),
        "Size": (size, "")}, -900, 100, "EI halo billboard")
    MEL.connect_material_property(wpo, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    color = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 600)
    color.set_editor_property("parameter_name", "Color")
    color.set_editor_property("default_value", unreal.LinearColor(1.0, 0.7, 0.42, 1.0))
    strength = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, 800)
    strength.set_editor_property("parameter_name", "Strength")
    strength.set_editor_property("default_value", 0.0)
    out = custom_node(m, HALO_PIXEL_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 500), ""),
        "Color": (color, "RGB"), "Strength": (strength, ""),
        "Scene": (MEL.create_material_expression(m, unreal.MaterialExpressionSceneDepth, -1300, 900), ""),
        "Pixel": (MEL.create_material_expression(m, unreal.MaterialExpressionPixelDepth, -1300, 1000), "")}, -800, 600, "EI halo")
    MEL.connect_material_property(out, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


# gfx_grass (terrain_details.gd GRASS_SHADER): the tuft's blades turned,
# stretched and leant by the instance's shape (custom data 3..6: seed, blade
# count, lean, width), collapsed beyond the blade count and from 28 to 36 m
# from the focus; a local-space offset in centimetres. UE local x / y is the
# remake's horizontal xz, z its y.
# CL-989. Keep the primary silhouette intact. For shadow maps and the RT
# geometry update use the same stable subset for the shape AND the sway so
# a collapsed blade cannot still sweep out a triangle in the wind.
# Scale both linear dimensions by the square root of the contact weight.
# Linear scale would halve the combined blade area at the crossover.
GRASS_SHAPE_HLSL = """
float fade = sqrt(1.0 - smoothstep(20.0, 36.0, distance(P.xy, Focus.xy) / 100.0));
float tip = UV.y;
float blade = floor(UV.x + 0.5);
float shape = frac(sin(Seed * 91.73 + blade * 31.17) * 43758.5453);
float turn = (shape - 0.5) * 0.55;
float c = cos(turn), s = sin(turn);
float2 h = float2(c * L.x + s * L.y, -s * L.x + c * L.y) * max(Width, 0.85);
float z = L.z * (0.90 + shape * 0.20);
// gfx_vegetation_interaction: pressed blades sink by up to half their height.
float2 ei = float2(P.x, -P.y) / 100.0;
float2 pd = abs(ei - PF.xy);
float pfade = 1.0 - smoothstep(27.0, 30.0, max(pd.x, pd.y));
z *= 1.0 - Texture2DSampleLevel(Pressure, PressureSampler, ei / 64.0, 0).b * pfade * tip * 0.5;
float2 lean = normalize(float2(sin(blade * 2.4 + Seed), cos(blade * 2.4 + Seed)));
h += lean * tip * tip * max(Lean, 0.04) * 100.0;
float present = step(blade + 0.5, clamp(Count, 10.0, 14.0));
#if SHADOW_DEPTH_SHADER || RAYTRACING_DYNAMIC_GEOMETRY_CONVERTER
present *= (1.0 - ShadowFade) * step(0.5, frac(Seed + blade * 0.618034));
#endif
return float3(h, z) * (fade * present) - L;
"""
# The sway (ei_vegetation_sway at the tuft, x tip^2 x 0.04 x wind strength),
# a world offset in centimetres along the wind.
GRASS_SWAY_HLSL = """
float fade = sqrt(1.0 - smoothstep(20.0, 36.0, distance(P.xy, Focus.xy) / 100.0));
float blade = floor(UV.x + 0.5);
float present = step(blade + 0.5, clamp(Count, 10.0, 14.0));
#if SHADOW_DEPTH_SHADER || RAYTRACING_DYNAMIC_GEOMETRY_CONVERTER
present *= (1.0 - ShadowFade) * step(0.5, frac(Seed + blade * 0.618034));
#endif
float2 o = P.xy / 100.0;
float along = dot(o, S.xy);
float storm = saturate((S.w - 0.1) / 0.9);
float gust = (0.32 + 0.06 * storm
    + (0.18 + 0.03 * storm) * sin(along * 0.78539816 - Ph.x + Seed * 4.0 * 0.18)
    + (0.10 + 0.06 * storm) * sin(along * 0.36959914 - Ph.y)) / 0.75;
float k = gust * UV.y * UV.y * 0.04 * S.z * fade * present;
// gfx_vegetation_interaction: pushed away from the bodies (EI x / y -> UE x / -y).
float2 ei = float2(P.x, -P.y) / 100.0;
float2 pd = abs(ei - PF.xy);
float pfade = 1.0 - smoothstep(27.0, 30.0, max(pd.x, pd.y));
float3 pr = Texture2DSampleLevel(Pressure, PressureSampler, ei / 64.0, 0).rgb;
float2 push = (pr.rg * 2.0 - 1.0) * pfade * step(0.001, pr.b) * 0.35 * UV.y * UV.y * fade * present;
return float3(S.x * k + push.x, S.y * k - push.y, 0.0) * 100.0;
"""


# Match the per-blade geometry turn before the existing world-space leaf/up
# blend. Instance yaw is a separate rotation: horizontal instance scale is
# uniform and all grass instances remain Z-up, so these Z rotations commute.
# Keep this Seed/blade/turn prefix identical to GRASS_SHAPE_HLSL.
GRASS_NORMAL_HLSL = """
float blade = floor(UV.x + 0.5);
float shape = frac(sin(Seed * 91.73 + blade * 31.17) * 43758.5453);
float turn = (shape - 0.5) * 0.55;
float c = cos(turn), s = sin(turn);
float3 blade_normal = float3(c * N.x + s * N.y, -s * N.x + c * N.y, N.z);
return normalize(lerp(blade_normal * Sign, float3(0.0, 0.0, 1.0), W));
"""


# Fitted on the zone 1 route against the traced remake (noon and 22:00): the
# meadow's brightness and blade contrast; 0 left it 0.56..0.82 of the remake
# and too contrasty, the raster path's 0.80 1.2..1.8 and flat.
GRASS_GROUND_NORMAL = 0.3


def grass_response(m, base, normal):
    # Both LODs receive the same soft self-occlusion, including in sampled
    # lighting where the raster response returns the albedo unchanged.
    shade = custom_node(m, "return Base * lerp(0.68, 1.34, smoothstep(0.0, 0.85, UV.y));",
        unreal.CustomMaterialOutputType.CMOT_FLOAT3, {"Base": base,
        "UV": (MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -600, 1100), "")},
        -350, 1100, "EI grass root occlusion")
    # gfx.gd light_code on grass: lin(max(ambient, sun x n.l)), and the shadow's half only as far as the blade faces the
    # sun, so a low sun leaves tufts at the ambient: 17 21 1 against 28 30 1 at dusk on the engine's sky alone.
    arena_set = arena_collection()
    lit = custom_node(m, ARENA_FIGURE_RESPONSE_HLSL.replace("EI_OBJECTS_COEFF", "1.0"), unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Col": (shade, ""), "N": normal, "Fill": (collection_param(m, arena_set, "Fill", -300, 1300), ""),
        "ToSun": (collection_param(m, arena_set, "ToSun", -300, 1400), ""), "SunC": (collection_param(m, arena_set, "SunLight", -300, 1500), ""),
        "Amb": (collection_param(m, arena_set, "AmbientLight", -300, 1600), "")}, 0, 1200, "EI grass raster light",
        (("Glow", unreal.CustomMaterialOutputType.CMOT_FLOAT3),))
    MEL.connect_material_property(lit, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(lit, "Glow", unreal.MaterialProperty.MP_EMISSIVE_COLOR)


def grass(collection):
    m = fresh_material("M_EIGrass")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    data = []
    for i in range(7):
        d = MEL.create_material_expression(m, unreal.MaterialExpressionPerInstanceCustomData, -1600, -300 + i * 110)
        d.set_editor_property("data_index", i)
        data.append(d)
    rg = MEL.create_material_expression(m, unreal.MaterialExpressionAppendVector, -1400, -300)
    MEL.connect_material_expressions(data[0], "", rg, "A")
    MEL.connect_material_expressions(data[1], "", rg, "B")
    rgb = MEL.create_material_expression(m, unreal.MaterialExpressionAppendVector, -1250, -300)
    MEL.connect_material_expressions(rg, "", rgb, "A")
    MEL.connect_material_expressions(data[2], "", rgb, "B")
    # The blade's shade (0.88 at the root to 1 at the tip) rides in the vertex colour.
    vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -1250, -150)
    albedo = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -1050, -300)
    MEL.connect_material_expressions(rgb, "", albedo, "A")
    MEL.connect_material_expressions(vc, "R", albedo, "B")
    # ei_leaf 0.35: both sides of a thin leaf pass a little of the light (x LeafGain 0.22).
    leaf = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -850, -200)
    MEL.connect_material_expressions(albedo, "", leaf, "A")
    leaf_gain = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1250, -100)
    leaf_gain.set_editor_property("parameter_name", "LeafGain")
    leaf_gain.set_editor_property("default_value", 0.35 * 0.22)
    MEL.connect_material_expressions(leaf_gain, "", leaf, "B")
    MEL.connect_material_property(leaf, "", unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    MEL.connect_material_property(constant(m, 1.0, -850, 0), "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(constant(m, 0.0, -850, 80), "", unreal.MaterialProperty.MP_SPECULAR)
    # The traced remake (scene_raytrace_shader.gd, EI_GRASS_LIGHT) lights a
    # blade's sun with its own normal but its ambient with the traced light at
    # its root, where the procedural blades occlude nothing; the raster path
    # uses mix(N, up, 0.80) for both. Lumen takes one normal for both (a bent
    # normal does not reach its indirect light), so the blade normal leans
    # GroundNormal of the way to the ground's; world space, on the viewed side.
    m.set_editor_property("tangent_space_normal", False)
    ground_share = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1100, 330)
    ground_share.set_editor_property("parameter_name", "GroundNormal")
    ground_share.set_editor_property("default_value", GRASS_GROUND_NORMAL)
    uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1600, 700)
    up_normal = custom_node(m, GRASS_NORMAL_HLSL,
        unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
            "N": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -1100, 150), ""),
            "Sign": (MEL.create_material_expression(m, unreal.MaterialExpressionTwoSidedSign, -1100, 250), ""),
            "W": (ground_share, ""), "UV": (uv, ""), "Seed": (data[3], "")}, -850, 160, "EI grass normal")
    MEL.connect_material_property(up_normal, "", unreal.MaterialProperty.MP_NORMAL)
    grass_response(m, (albedo, ""), (up_normal, ""))
    focus = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1600, 600)
    focus.set_editor_property("parameter_name", "Focus")
    wpos = MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1600, 800)
    pressure = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1600, 1150)
    pressure.set_editor_property("parameter_name", "Pressure")
    pressure.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    pressure_focus = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1600, 1250)
    pressure_focus.set_editor_property("parameter_name", "PressureFocus")
    # Render-owner snapshots, four exact float4 texels: wind, phases, culling
    # focus, pressure focus. Both WPO evaluations use a matched rendered pair;
    # no Time/tick/50ms-pressure history is inferred by this graph.
    state = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1600, 1370)
    state.set_editor_property("parameter_name", "GrassState")
    state.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    state.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    previous_state = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1600, 1480)
    previous_state.set_editor_property("parameter_name", "GrassPreviousState")
    previous_state.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    previous_state.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    previous_pressure = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1600, 1590)
    previous_pressure.set_editor_property("parameter_name", "GrassPreviousPressure")
    previous_pressure.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    local_position = MEL.create_material_expression(m, unreal.MaterialExpressionLocalPosition, -1600, 500)

    def rendered_state(texture, slot, y):
        # Load, rather than filtered UV sampling, preserves the exact float4.
        return custom_node(m, "return State.Load(int3(int(Slot), 0, 0));",
            unreal.CustomMaterialOutputType.CMOT_FLOAT4,
            {"State": (texture, ""), "Slot": (constant(m, slot, -1800, y), "")},
            -1400, y, "EI grass rendered state " + str(slot))

    # Set on each HISM by AEIGrass::Tick, zero outside responsive PT.
    shadow_fade = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1600, 1620)
    shadow_fade.set_editor_property("parameter_name", "TraceShadowFade")
    shadow_fade.set_editor_property("use_custom_primitive_data", True)
    shadow_fade.set_editor_property("primitive_data_index", 0)

    def deformation_values(wind_state, phases, culling_focus, pressed_focus, pressure_texture, y):
        shape = custom_node(m, GRASS_SHAPE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
            "ShadowFade": (shadow_fade, ""),
            "L": (local_position, ""), "UV": (uv, ""), "P": (wpos, ""), "Focus": (culling_focus, ""),
            "Seed": (data[3], ""), "Count": (data[4], ""), "Lean": (data[5], ""), "Width": (data[6], ""),
            "Pressure": (pressure_texture, ""), "PF": (pressed_focus, "")}, -1200, y, "EI grass shape")
        to_world = MEL.create_material_expression(m, unreal.MaterialExpressionTransform, -950, y)
        to_world.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        to_world.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        MEL.connect_material_expressions(shape, "", to_world, "")
        sway_node = custom_node(m, GRASS_SWAY_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
            "ShadowFade": (shadow_fade, ""),
            "UV": (uv, ""), "P": (wpos, ""), "Focus": (culling_focus, ""), "Seed": (data[3], ""), "Count": (data[4], ""),
            "S": (wind_state, ""), "Ph": (phases, ""), "Pressure": (pressure_texture, ""), "PF": (pressed_focus, "")},
            -1200, y + 100, "EI grass sway")
        wpo = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, -700, y)
        MEL.connect_material_expressions(to_world, "", wpo, "A")
        MEL.connect_material_expressions(sway_node, "", wpo, "B")
        return wpo

    def deformation(texture, pressure_texture, y):
        return deformation_values(rendered_state(texture, 0, y), rendered_state(texture, 1, y + 100),
            rendered_state(texture, 2, y + 200), rendered_state(texture, 3, y + 300), pressure_texture, y)

    # SceneCapturePassSwitch is not present in these 5.8 engines. The supported
    # per-view UserFlag test is the ownership selector; reflection switch also
    # handles internal cube views that inherit a main-view uniform buffer.
    live_pressure = MEL.create_material_expression(m, unreal.MaterialExpressionTextureObjectParameter, -1600, 1700)
    live_pressure.set_editor_property("parameter_name", "GrassLivePressure")
    live_pressure.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))

    def live_wind(name, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionCollectionParameter, -1600, y)
        node.set_editor_property("collection", collection)
        node.set_editor_property("parameter_name", name)
        return node

    live = deformation_values(live_wind("WindState", 3000), live_wind("WindPhases", 3100),
        focus, pressure_focus, live_pressure, 3000)
    owner = MEL.create_material_expression(m, unreal.MaterialExpressionPostVolumeUserFlagTest, -700, 3500)
    owner.set_editor_property("const_bit_index", 30)

    def owning_view_or_live(primary, y):
        choose = MEL.create_material_expression(m, unreal.MaterialExpressionIf, -500, y)
        MEL.connect_material_expressions(owner, "", choose, "A")
        MEL.connect_material_expressions(constant(m, 0.5, -700, y + 100), "", choose, "B")
        MEL.connect_material_expressions(primary, "", choose, "A > B")
        MEL.connect_material_expressions(live, "", choose, "A == B")
        MEL.connect_material_expressions(live, "", choose, "A < B")
        capture = MEL.create_material_expression(m, unreal.MaterialExpressionReflectionCapturePassSwitch, -300, y)
        MEL.connect_material_expressions(choose, "", capture, "Default")
        MEL.connect_material_expressions(live, "", capture, "Reflection")
        return capture

    current = deformation(state, pressure, 500)
    previous = deformation(previous_state, previous_pressure, 1800)
    wpo = MEL.create_material_expression(m, unreal.MaterialExpressionPreviousFrameSwitch, -450, 600)
    MEL.connect_material_expressions(owning_view_or_live(current, 500), "", wpo, "Current Frame")
    MEL.connect_material_expressions(owning_view_or_live(previous, 1800), "", wpo, "Previous Frame")
    MEL.connect_material_property(wpo, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    return m


# gfx_grass far field (far_grass.gd SHADER): a patch is visible from 28 to
# 36 m from the focus (the near tufts collapse there); a fine-only root
# (membership 0) fades out from 80 to 96 m of depth and every patch before
# the fog's end (Fog: start, end in metres). FAR_GRASS_SHRINK_HLSL scales the
# patch about its root by that (local); FAR_GRASS_SWAY_HLSL bends its tips in
# the world wind (MPC_EIWind, the near grass's gust) by 0.035 x tip^2.
FAR_GRASS_FADE_HLSL = """
float fd = distance(P.xy, Focus.xy) / 100.0;
float depth = distance(P, Cam) / 100.0;
float f = sqrt(smoothstep(20.0, 36.0, fd));
// Match the tile planner on the ground. Only fog follows the elevated eye.
if (Member < 0.5) f *= sqrt(1.0 - smoothstep(80.0, 96.0, fd));
f *= 1.0 - smoothstep(max(Fog.x, Fog.y - 16.0), Fog.y, depth);
"""
FAR_GRASS_SHRINK_HLSL = FAR_GRASS_FADE_HLSL + """
return L * (f - 1.0);
"""
FAR_GRASS_SWAY_HLSL = FAR_GRASS_FADE_HLSL + """
float2 o = P.xy / 100.0;
float along = dot(o, S.xy);
float storm = saturate((S.w - 0.1) / 0.9);
float gust = (0.32 + 0.06 * storm
    + (0.18 + 0.03 * storm) * sin(along * 0.78539816 - Ph.x + Seed * 4.0 * 0.18)
    + (0.10 + 0.06 * storm) * sin(along * 0.36959914 - Ph.y)) / 0.75;
float k = gust * UV.y * UV.y * 0.035 * S.z * f;
return float3(S.x * k, S.y * k, 0.0) * 100.0;
"""


def far_grass(collection):
    m = fresh_material("M_EIFarGrass")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    data = []
    for i in range(5):
        d = MEL.create_material_expression(m, unreal.MaterialExpressionPerInstanceCustomData, -1600, -300 + i * 110)
        d.set_editor_property("data_index", i)
        data.append(d)
    rg = MEL.create_material_expression(m, unreal.MaterialExpressionAppendVector, -1400, -300)
    MEL.connect_material_expressions(data[0], "", rg, "A")
    MEL.connect_material_expressions(data[1], "", rg, "B")
    rgb = MEL.create_material_expression(m, unreal.MaterialExpressionAppendVector, -1250, -300)
    MEL.connect_material_expressions(rg, "", rgb, "A")
    MEL.connect_material_expressions(data[2], "", rgb, "B")
    leaf = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -850, -200)
    MEL.connect_material_expressions(rgb, "", leaf, "A")
    MEL.connect_material_expressions(constant(m, 0.35 * 0.22, -1050, -100), "", leaf, "B")
    MEL.connect_material_property(leaf, "", unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    MEL.connect_material_property(constant(m, 1.0, -850, 0), "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(constant(m, 0.0, -850, 80), "", unreal.MaterialProperty.MP_SPECULAR)
    # The remake's vertex NORMAL = mix(N, up, 0.80), in world space on the
    # viewed side, so the sparse distant patches light like the meadow under them.
    m.set_editor_property("tangent_space_normal", False)
    up_normal = custom_node(m, "return normalize(lerp(N * Sign, float3(0.0, 0.0, 1.0), 0.80));",
        unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
            "N": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -1100, 150), ""),
            "Sign": (MEL.create_material_expression(m, unreal.MaterialExpressionTwoSidedSign, -1100, 250), "")}, -850, 160, "EI far grass normal")
    MEL.connect_material_property(up_normal, "", unreal.MaterialProperty.MP_NORMAL)
    grass_response(m, (rgb, ""), (up_normal, ""))
    focus = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1600, 600)
    focus.set_editor_property("parameter_name", "Focus")
    fog = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1600, 700)
    fog.set_editor_property("parameter_name", "Fog")
    fog.set_editor_property("default_value", unreal.LinearColor(100.0, 300.0, 0.0, 0.0))
    uv = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1600, 800)
    wpos = MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1600, 900)
    cam = MEL.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -1600, 1000)
    common = {"P": (wpos, ""), "Cam": (cam, ""), "Focus": (focus, "RGB"), "Fog": (fog, "RGB"), "Member": (data[4], "")}
    shrink = custom_node(m, FAR_GRASS_SHRINK_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, dict(common, **{
        "L": (MEL.create_material_expression(m, unreal.MaterialExpressionLocalPosition, -1600, 500), "")}), -1200, 500, "EI far grass fade")
    to_world = MEL.create_material_expression(m, unreal.MaterialExpressionTransform, -950, 500)
    to_world.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    to_world.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    MEL.connect_material_expressions(shrink, "", to_world, "")

    def wind(name, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionCollectionParameter, -1600, y)
        node.set_editor_property("collection", collection)
        node.set_editor_property("parameter_name", name)
        return node

    sway_node = custom_node(m, FAR_GRASS_SWAY_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, dict(common, **{
        "UV": (uv, ""), "Seed": (data[3], ""), "S": (wind("WindState", 1100), ""), "Ph": (wind("WindPhases", 1200), "")}),
        -1200, 800, "EI far grass sway")
    wpo = MEL.create_material_expression(m, unreal.MaterialExpressionAdd, -700, 600)
    MEL.connect_material_expressions(to_world, "", wpo, "A")
    MEL.connect_material_expressions(sway_node, "", wpo, "B")
    MEL.connect_material_property(wpo, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    return m


def lightning():
    # The original bolt strips and end glows (lightning.gd _strip_mat /
    # _glow_mat): unlit, additive with alpha (colour x texture alpha x vertex
    # alpha: the end points fade, the glow cells are soft), two-sided, no depth
    # write, 1.35 x for the bloom (the remake's glow boost).
    m = fresh_material("M_EILightning")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("use_translucency_vertex_fog", False)
    tex = texture_sample(m, -700, 0)
    vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -700, 250)
    rgb = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -450, 0)
    alpha = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -550, 250)
    MEL.connect_material_expressions(tex, "A", alpha, "A")
    MEL.connect_material_expressions(vc, "A", alpha, "B")
    MEL.connect_material_expressions(tex, "RGB", rgb, "A")
    MEL.connect_material_expressions(alpha, "", rgb, "B")
    out = MEL.create_material_expression(m, unreal.MaterialExpressionMultiply, -250, 0)
    MEL.connect_material_expressions(rgb, "", out, "A")
    MEL.connect_material_expressions(constant(m, 1.35, -450, 200), "", out, "B")
    MEL.connect_material_property(out, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


# gfx_waterfalls (waterfall_shader.gd): the shell keeps the water's vertex
# waves (WAVE_HLSL, the same parameters, copied from the water each frame)
# lifted 4.5 cm along the normal; its foam flows down UV (across, free-fall
# seconds) on the 16 s fall clock. GLSL mod, not fmod: across is signed.
WATERFALL_LIFT_HLSL = """
return Wave + normalize(N) * 4.5;
"""
WATERFALL_FOAM_HLSL = """
float flow = (UV.y - Clock) * 4.0;
float2 pts[2] = {float2(UV.x * 2.4, flow), float2(UV.x * 7.0, flow * 2.0)};
float n[2];
for (int k = 0; k < 2; ++k) {
	float2 i = floor(pts[k]), f = frac(pts[k]);
	f = f * f * (3.0 - 2.0 * f);
	float h[4];
	for (int c = 0; c < 4; ++c) {
		float2 p = i + float2(c & 1, c >> 1);
		p = p - 64.0 * floor(p / 64.0);
		h[c] = frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
	}
	n[k] = lerp(lerp(h[0], h[1], f.x), lerp(h[2], h[3], f.x), f.y);
}
float foam = smoothstep(0.28, 0.8, n[0] * 0.65 + n[1] * 0.35);
Op = clamp(A * (0.08 + foam * 0.58), 0.0, 0.68);
return lerp(float3(0.64, 0.77, 0.80), float3(0.96, 0.99, 1.0), foam);
"""


def waterfall():
    m = fresh_material("M_EIWaterfall")
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    m.set_editor_property("two_sided", True)

    def scalar(name, value, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        return node

    uv0 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 0)
    uv1 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 700)
    uv1.set_editor_property("coordinate_index", 1)
    vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -1300, 200)
    grad = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 1500)
    grad.set_editor_property("parameter_name", "Gradient")
    grad.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
    grad_xy = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -1100, 1500)
    grad_xy.set_editor_property("r", True)
    grad_xy.set_editor_property("g", True)
    MEL.connect_material_expressions(grad, "", grad_xy, "")
    rgb = MEL.create_material_expression(m, unreal.MaterialExpressionComponentMask, -1100, 1600)
    rgb.set_editor_property("r", True)
    rgb.set_editor_property("g", True)
    rgb.set_editor_property("b", True)
    MEL.connect_material_expressions(vc, "", rgb, "")
    wave = custom_node(m, WAVE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 600), ""),
        "W": (uv1, ""), "Phase": (scalar("WavePhase", 6.2831854820251465, 800), ""), "Ticks": (scalar("WaveTicks", 0.0, 900), ""),
        "Amplitude": (scalar("WaveAmplitude", 0.12, 1000), ""), "Force": (scalar("WaveForce", 0.4, 1100), ""),
        "Enable": (scalar("Waves", 0.0, 1200), ""), "Grad": (grad_xy, ""), "Rgb": (rgb, "")},
        -900, 800, "EI water waves", (("Spec", unreal.CustomMaterialOutputType.CMOT_FLOAT3),))
    lift = custom_node(m, WATERFALL_LIFT_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Wave": (wave, ""), "N": (MEL.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -900, 1100), "")},
        -600, 900, "EI waterfall lift")
    MEL.connect_material_property(lift, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    foam = custom_node(m, WATERFALL_FOAM_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "UV": (uv0, ""), "Clock": (scalar("FallClock", 0.0, 100), ""), "A": (vc, "A")},
        -900, 100, "EI waterfall foam", ("Op",))
    MEL.connect_material_property(foam, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(foam, "Op", unreal.MaterialProperty.MP_OPACITY)
    MEL.connect_material_property(constant(m, 1.0, -600, 300), "", unreal.MaterialProperty.MP_ROUGHNESS)
    return m


# The spray (waterfall_shader.gd SPRAY): every billboard's anchor, corner
# (UV0), seed and role (UV1: 0 lip, 1 impact, 2 mist) and the downstream
# direction (UV2, Unreal axes) pose it on the fall clock: periods 4 / 2 / 8 s,
# lives 0.8 / 0.7 / 3 s, the droplets thrown and falling at 4.9 m/s^2, the
# mist rising and growing. A camera-facing quad; unlit, its colour the
# hour's clamp(ambient + 0.6 x sun) (Light).
SPRAY_POSE_HLSL = """
float role = floor(R.y + 0.5);
float seed = R.x;
float period = role > 1.5 ? 8.0 : (role > 0.5 ? 2.0 : 4.0);
float age = fmod(Clock + seed * period, period);
float life = role > 1.5 ? 3.0 : (role > 0.5 ? 0.7 : 0.8);
float t = min(age, life);
float3 d = float3(D.x, D.y, 0.0);
float3 across = float3(-D.y, D.x, 0.0);
float spread = frac(seed * 17.7) - 0.5;
float3 off;
float extent;
if (role > 1.5) {
	off = d * t * 0.35 + across * spread * t * 0.7 + float3(0.0, 0.0, t * 0.35);
	extent = 0.3 + t * 0.28;
} else if (role > 0.5) {
	off = d * t * 0.6 + across * spread * t * 2.0 + float3(0.0, 0.0, t * 2.6 - 4.9 * t * t);
	extent = 0.045 + seed * 0.065;
} else {
	off = d * t * 1.6 + across * spread * t * 0.6 + float3(0.0, 0.0, t * 0.3 - 4.9 * t * t);
	extent = 0.055 + seed * 0.065;
}
float3 c = P + off * 100.0;
float3 fwd = Cam - c;
fwd *= rsqrt(max(dot(fwd, fwd), 1e-6));
float3 up0 = abs(fwd.z) > 0.99 ? float3(1.0, 0.0, 0.0) : float3(0.0, 0.0, 1.0);
float3 right = normalize(cross(up0, fwd));
float3 up = cross(fwd, right);
float2 q = UV * 2.0 - 1.0;
return c + (right * q.x + up * q.y) * extent * 100.0 - P;
"""
SPRAY_PIXEL_HLSL = """
float role = floor(R.y + 0.5);
float seed = R.x;
float period = role > 1.5 ? 8.0 : (role > 0.5 ? 2.0 : 4.0);
float age = fmod(Clock + seed * period, period);
float life = role > 1.5 ? 3.0 : (role > 0.5 ? 0.7 : 0.8);
float fade = max(0.0, 1.0 - age / life);
float op = role > 1.5 ? fade * min(age * 3.0, 1.0) * 0.12 : (role > 0.5 ? fade * 0.6 : fade * 0.5);
float2 q = UV * 2.0 - 1.0;
float soft = max(0.0, 1.0 - dot(q, q));
soft *= soft;
Op = clamp(soft * op, 0.0, 0.6);
return float3(0.85, 0.94, 1.0) * Light;
"""


def water_spray():
    m = fresh_material("M_EIWaterSpray")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    uv0 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 0)
    uv1 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 100)
    uv1.set_editor_property("coordinate_index", 1)
    uv2 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1300, 200)
    uv2.set_editor_property("coordinate_index", 2)
    clock = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, 300)
    clock.set_editor_property("parameter_name", "FallClock")
    clock.set_editor_property("default_value", 0.0)
    pose = custom_node(m, SPRAY_POSE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 400), ""),
        "Cam": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -1300, 500), ""),
        "UV": (uv0, ""), "R": (uv1, ""), "D": (uv2, ""), "Clock": (clock, "")}, -900, 300, "EI spray billboard")
    MEL.connect_material_property(pose, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    light = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1300, 700)
    light.set_editor_property("parameter_name", "Light")
    light.set_editor_property("default_value", unreal.LinearColor(0.6, 0.6, 0.6, 1.0))
    pixel = custom_node(m, SPRAY_PIXEL_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "UV": (uv0, ""), "R": (uv1, ""), "Clock": (clock, ""), "Light": (light, "RGB")}, -900, 600, "EI spray", ("Op",))
    MEL.connect_material_property(pixel, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(pixel, "Op", unreal.MaterialProperty.MP_OPACITY)
    return m


# gfx_weather_mist (weather_mist.gd SHADER): a Volume-domain material on a
# cell's box adds the remake's FogVolume density to the volumetric fog: the
# 6 x 6 source mask (water share, swamp share, surface height) tapered over
# a quarter texel at empty neighbours, a 4 m layer over the surface, broad
# wisps drifted by the wind, x the hour's / wetness's weights x DensityCap x
# Reveal, per metre as in the remake (voxelization scales a volume material's
# extinction by 1/100 to the fog's per-cm units).
MIST_HLSL = """
float2 xy = float2(P.x, -P.y) / 100.0;
float2 grid = (xy - Origin.xy) / 2.0;
int2 q = int2(floor(grid));
float4 source = Mask.Load(int3(clamp(q, int2(0, 0), int2(5, 5)), 0));
#define EI_MIST_COVER(k) ((any((k) < int2(0, 0)) || any((k) > int2(5, 5))) ? 0.0 : Mask.Load(int3((k), 0)).a)
float coverage = EI_MIST_COVER(q);
float2 edge = frac(grid) * 2.0;
if (EI_MIST_COVER(q + int2(-1, 0)) < 0.5) coverage *= smoothstep(0.0, 0.5, edge.x);
if (EI_MIST_COVER(q + int2(1, 0)) < 0.5) coverage *= smoothstep(0.0, 0.5, 2.0 - edge.x);
if (EI_MIST_COVER(q + int2(0, -1)) < 0.5) coverage *= smoothstep(0.0, 0.5, edge.y);
if (EI_MIST_COVER(q + int2(0, 1)) < 0.5) coverage *= smoothstep(0.0, 0.5, 2.0 - edge.y);
#undef EI_MIST_COVER
float height = P.z / 100.0 - source.b;
float layer = smoothstep(0.0, 0.30, height) * (1.0 - smoothstep(3.0, 4.0, height)) * exp(-max(height, 0.0) * 0.30);
float2 a = xy + Drift.xy;
float wisp = 0.55 + 0.35 * sin(dot(a, float2(0.12, 0.08))) + 0.10 * cos(dot(a, float2(-0.07, 0.10)));
float density = Cap * dot(source.rg, Weights.xy) * coverage * layer * wisp * Reveal;
return density;
"""


def water_mist():
    m = fresh_material("M_EIWaterMist")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_VOLUME)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)

    def param(cls, name, y, value=None):
        node = MEL.create_material_expression(m, cls, -1200, y)
        node.set_editor_property("parameter_name", name)
        if value is not None:
            node.set_editor_property("default_value", value)
        return node

    mask = param(unreal.MaterialExpressionTextureObjectParameter, "SourceMask", 0)
    mask.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    density = custom_node(m, MIST_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1200, -100), ""),
        "Mask": (mask, ""),
        "Origin": (param(unreal.MaterialExpressionVectorParameter, "CellOrigin", 100, unreal.LinearColor(0, 0, 0, 0)), ""),
        "Drift": (param(unreal.MaterialExpressionVectorParameter, "Drift", 200, unreal.LinearColor(0, 0, 0, 0)), ""),
        "Weights": (param(unreal.MaterialExpressionVectorParameter, "Weights", 300, unreal.LinearColor(0, 0, 0, 0)), ""),
        "Cap": (param(unreal.MaterialExpressionScalarParameter, "DensityCap", 400, 0.0), ""),
        "Reveal": (param(unreal.MaterialExpressionScalarParameter, "Reveal", 500, 0.0), "")}, -800, 100, "EI water mist")
    albedo = MEL.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -500, -100)
    albedo.set_editor_property("constant", unreal.LinearColor(0.90, 0.93, 0.94, 1.0))
    # Volume domain: Base Color is the albedo, Subsurface Color the extinction.
    MEL.connect_material_property(albedo, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(density, "", unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    return m


# gfx_ambient_particles (ambient_particles.gd SHADER): each six-vertex quad
# sits at its anchor (UV1 seed, kind; UV2 size); the shared program gives the
# particle's world point on the terrain clock (Seconds): its phase over the
# kind's period, the rise or fall, the wander and the wind's drift (WindState
# is in the remake's XZ plane, Unreal's XY). Metres; Unreal axes.
AMBIENT_POINT_HLSL = """
float kind = floor(R.y + 0.5);
float seed = R.x;
float period = kind == 0.0 ? 60.0 : (kind == 1.0 ? 12.0 : (kind == 4.0 ? 4.0 : 18.0));
float phase = frac(Seconds / period + seed);
float wave = Seconds * 0.7 + seed * 31.0;
float wander = kind == 0.0 ? 0.0 : 0.22;
float3 off = float3(sin(wave) * wander, cos(wave * 0.8) * wander, 0.0);
float height = 0.3 + phase * 2.0;
if (kind == 1.0) height = 0.15 + (1.0 - phase) * 3.0;
if (kind == 4.0) height = 0.10 + phase * 2.5;
if (kind == 5.0) height = 0.15 + phase * 0.75;
if (kind == 6.0) height = 0.3 + (1.0 - phase) * 2.0;
if (kind == 7.0) height = 0.8 + sin(wave * 0.4) * 0.35;
if (kind != 7.0 && kind != 3.0) off.xy += Wind.xy * Wind.z * (phase - 0.5) * 1.2;
off.z = height;
"""

# The remake's MODELVIEW keeps the quad in the view plane: the view's right
# and up axes (Right, Up) scaled by the particle's size.
AMBIENT_POSE_HLSL = AMBIENT_POINT_HLSL + """
float2 q = UV - 0.5;
return off * 100.0 + (Right * q.x - Up * q.y) * S.x * 100.0;
"""

# The presence (phase ends, 18 to 24 m from the focus, the night, rain and
# snow by kind, fireflies' twinkle, 1.5 m fades round the nearest units in
# the Threats texture: Unreal metres and radius) and the kind's colour, lit
# by mix(1, 0.3, night) except embers and fireflies; a soft round dot
# (leaves 1.8 x wider). The particle's centre is the pixel less its corner.
AMBIENT_PIXEL_HLSL = AMBIENT_POINT_HLSL + """
float2 q = UV - 0.5;
float3 centre = (P - (Right * q.x - Up * q.y) * S.x * 100.0) / 100.0;
float presence = smoothstep(0.0, 0.12, phase) * (1.0 - smoothstep(0.82, 1.0, phase));
presence *= 1.0 - smoothstep(18.0, 24.0, distance(centre.xy, Focus.xy));
float night = Env.x, rain = Env.y, snow = Env.z;
if (kind == 0.0) presence *= (1.0 - 0.8 * night) * (1.0 - 0.95 * rain) * (1.0 - snow);
if (kind == 1.0) presence *= (1.0 - 0.4 * rain) * (1.0 - 0.8 * snow);
if (kind == 5.0) presence *= (1.0 - 0.97 * rain) * (1.0 - 0.7 * snow);
if (kind == 6.0) presence *= (1.0 - 0.9 * rain) * (1.0 - 0.9 * snow);
if (kind == 7.0) presence *= night * (1.0 - rain) * (1.0 - snow) * (0.45 + 0.55 * sin(wave * 1.3) * sin(wave * 1.3));
for (int i = 0; i < 16; i++) {
	if (float(i) >= Count) break;
	float4 t = Threats.Load(int3(i, 0, 0));
	presence *= smoothstep(t.w, t.w + 1.5, distance(centre, t.xyz));
}
float2 d = q * 2.0;
if (kind == 1.0) d.x *= 1.8;
float edge = 1.0 - smoothstep(0.35, 1.0, dot(d, d));
float3 colour = float3(0.72, 0.68, 0.46);
if (kind == 1.0) colour = float3(0.45, 0.36, 0.12);
if (kind == 2.0) colour = float3(0.43, 0.47, 0.46);
if (kind == 3.0) colour = float3(0.46, 0.43, 0.39);
if (kind == 4.0) colour = float3(1.0, 0.34, 0.035);
if (kind == 5.0) colour = float3(0.60, 0.46, 0.27);
if (kind == 6.0) colour = float3(0.76, 0.85, 0.89);
if (kind == 7.0) colour = float3(0.66, 0.87, 0.25);
float lit = kind == 4.0 || kind == 7.0 ? 1.0 : lerp(1.0, 0.30, night);
Op = saturate(edge * presence * (kind == 5.0 ? 0.11 : (kind == 1.0 ? 0.75 : 0.38)));
return colour * lit;
"""


def ambient_particles():
    m = fresh_material("M_EIAmbientParticles")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)

    def param(cls, name, y, value=None):
        node = MEL.create_material_expression(m, cls, -1400, y)
        node.set_editor_property("parameter_name", name)
        if value is not None:
            node.set_editor_property("default_value", value)
        return node

    def view_axis(vector, y):
        axis = MEL.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -1600, y)
        axis.set_editor_property("constant", unreal.LinearColor(*vector, 0.0))
        node = MEL.create_material_expression(m, unreal.MaterialExpressionTransform, -1400, y)
        node.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_VIEW)
        node.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        MEL.connect_material_expressions(axis, "", node, "")
        return node

    uv0 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1400, 0)
    uv1 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1400, 100)
    uv1.set_editor_property("coordinate_index", 1)
    uv2 = MEL.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -1400, 200)
    uv2.set_editor_property("coordinate_index", 2)
    seconds = param(unreal.MaterialExpressionScalarParameter, "Seconds", 300, 0.0)
    wind = collection_param(m, unreal.load_asset(WIND), "WindState", -1400, 400)
    right = view_axis((1.0, 0.0, 0.0), 500)
    up = view_axis((0.0, 1.0, 0.0), 600)
    common = {"UV": (uv0, ""), "R": (uv1, ""), "S": (uv2, ""), "Seconds": (seconds, ""), "Wind": (wind, ""),
              "Right": (right, ""), "Up": (up, "")}
    pose = custom_node(m, AMBIENT_POSE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, common, -900, 300, "EI ambient billboard")
    MEL.connect_material_property(pose, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    threats = param(unreal.MaterialExpressionTextureObjectParameter, "Threats", 900)
    threats.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    pixel = custom_node(m, AMBIENT_PIXEL_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, dict(common, **{
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1400, 700), ""),
        "Focus": (param(unreal.MaterialExpressionVectorParameter, "Focus", 800, unreal.LinearColor(0, 0, 0, 0)), "RGB"),
        "Env": (param(unreal.MaterialExpressionVectorParameter, "Environment", 1000, unreal.LinearColor(0, 0, 0, 0)), "RGB"),
        "Threats": (threats, ""),
        "Count": (param(unreal.MaterialExpressionScalarParameter, "ThreatCount", 1100, 0.0), "")}), -900, 700, "EI ambient particle", ("Op",))
    MEL.connect_material_property(pixel, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(pixel, "Op", unreal.MaterialProperty.MP_OPACITY)
    return m


# gfx.gd BORDER_FOG / ei_fog_of and sky.gd (ei::gfx::borderFog, lowerSkyFog):
# the map perimeter fades to the distance fog's colour (opaque across the
# outer 4 m, clear 17 m in) and the lower sky continues that colour, so the
# map's edge never shows against the dome. Scene color and depth must share
# the same jittered grid, before TSR/DLSS/Ray Reconstruction upscales color.
# Fog.rgb is the authored sRGB horizon color, Fog.a is the sky's radiance scale.
BORDER_FOG_HLSL = """
float3 f = saturate(Fog.rgb);
float3 linearFog = f <= 0.04045 ? f / 12.92 : pow((f + 0.055) / 1.055, 2.4);
float3 fog = linearFog * Fog.a * View.PreExposure;
float a;
if (Depth.r > 200000.0) {
	// Play maps continue the perimeter fog into the lower sky. The menu
	// keeps its textured sky dome and clouds.
	a = (1.0 - smoothstep(0.0, 0.35, -normalize(V).z)) * step(0.5, Size.w);
} else {
	float2 p = float2(P.x, -P.y) / 100.0;
	float b = Size.z + 1.0;
	float2 lo = min(p - b, 0.0);
	float2 hi = min(Size.xy - b - p, 0.0);
	float d = sqrt(dot(lo, lo) + dot(hi, hi));
	float width = max(Size.z - 3.0 * Size.w, 0.001);
	float w = min(d, width) / width;
	a = lerp(w, w * w, Size.w);
}
return lerp(Scene, fog, a * Enable);
"""


def border_fog():
    m = fresh_material("M_EIBorderFog")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_SCENE_COLOR_BEFORE_DOF)

    def scene(texture_id, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionSceneTexture, -700, y)
        node.set_editor_property("scene_texture_id", texture_id)
        return node

    def vector(name, y):
        node = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -700, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
        return node

    enable = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -700, 500)
    enable.set_editor_property("parameter_name", "Enable")
    enable.set_editor_property("default_value", 0.0)
    node = custom_node(m, BORDER_FOG_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "Scene": (scene(unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0, 0), "Color"),
        "Depth": (scene(unreal.SceneTextureId.PPI_SCENE_DEPTH, 100), "Color"),
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -700, 200), ""),
        "V": (MEL.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -700, 300), ""),
        "Fog": (vector("FogColour", 400), "RGBA"), "Size": (vector("MapSize", 450), "RGBA"), "Enable": (enable, "")},
        -300, 0, "EI border and lower sky fog")
    MEL.connect_material_property(node, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


def dim():
    # Interface800.dim_layer (a modal's backdrop, the main menu's Game setup):
    # the shown frame (after tonemapping and the border fog)
    # as dot(rgb, (0.125, 0.25, 0.0625)) grey, faded in by Amount.
    m = fresh_material("M_EIDim")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_SCENE_COLOR_AFTER_TONEMAPPING)
    m.set_editor_property("blendable_priority", 10)
    scene = MEL.create_material_expression(m, unreal.MaterialExpressionSceneTexture, -700, 0)
    scene.set_editor_property("scene_texture_id", unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    amount = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -700, 200)
    amount.set_editor_property("parameter_name", "Amount")
    amount.set_editor_property("default_value", 1.0)
    node = custom_node(m, "float g = dot(Scene.rgb, float3(0.125, 0.25, 0.0625));\nreturn lerp(Scene.rgb, g.xxx, Amount);",
                       unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                       {"Scene": (scene, "Color"), "Amount": (amount, "")}, -300, 0, "EI modal dim")
    MEL.connect_material_property(node, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


def gamma():
    # Options brightness / contrast / gamma (GameData._apply_display's screen
    # layer, gamma_ramp): the shown frame (after tonemapping, after M_EIDim:
    # priority 20) as clamp(clamp(pow(c, E) * K + Off) + Bright).
    m = fresh_material("M_EIGamma")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_SCENE_COLOR_AFTER_TONEMAPPING)
    m.set_editor_property("blendable_priority", 20)
    scene = MEL.create_material_expression(m, unreal.MaterialExpressionSceneTexture, -700, 0)
    scene.set_editor_property("scene_texture_id", unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    params = {}
    for i, (name, default) in enumerate((("Bright", 0.0), ("K", 1.0), ("Off", 0.0), ("E", 1.0))):
        p = MEL.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -700, 200 + 100 * i)
        p.set_editor_property("parameter_name", name)
        p.set_editor_property("default_value", default)
        params[name] = (p, "")
    node = custom_node(m, "float3 c = saturate(pow(max(Scene.rgb, 0.0), E) * K + Off);\nreturn saturate(c + Bright);",
                       unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                       dict({"Scene": (scene, "Color")}, **params), -300, 0, "EI gamma ramp")
    MEL.connect_material_property(node, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return m


def selection():
    # OrderMarks._sel_mat (option select_type 1's triangle under a selected
    # unit): unshaded, both faces, alpha blended, the vertex colour (green at
    # 128 / 255) as colour and opacity, depth tested.
    m = fresh_material("M_EISelection")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("use_translucency_vertex_fog", False)
    vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -400, 0)
    MEL.connect_material_property(vc, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.connect_material_property(vc, "A", unreal.MaterialProperty.MP_OPACITY)
    return m


def fish_material():
    # CL-546: the ambient fish, lit, both faces (the fins are single strips), coloured by the body's
    # vertex colour (a dark back, silvery flanks, a pale belly), with a wet sheen.
    m = fresh_material("M_EIFish")
    m.set_editor_property("two_sided", True)
    vc = MEL.create_material_expression(m, unreal.MaterialExpressionVertexColor, -500, 0)
    MEL.connect_material_property(vc, "", unreal.MaterialProperty.MP_BASE_COLOR)
    rough = MEL.create_material_expression(m, unreal.MaterialExpressionConstant, -500, 200)
    rough.set_editor_property("r", 0.32)
    MEL.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
    metal = MEL.create_material_expression(m, unreal.MaterialExpressionConstant, -500, 300)
    metal.set_editor_property("r", 0.25)
    MEL.connect_material_property(metal, "", unreal.MaterialProperty.MP_METALLIC)
    return m


def grass_material_only():
    # Targeted authoring must not recreate/save the shared collection or level.
    # Refuse before fresh_material can delete anything if its dependency is absent.
    collection = unreal.load_asset(WIND)
    if not isinstance(collection, unreal.MaterialParameterCollection):
        raise RuntimeError("M_EIGrass regeneration requires the existing MPC_EIWind")
    m = grass(collection)
    normal = MEL.get_material_property_input_node(m, unreal.MaterialProperty.MP_NORMAL)
    if not normal or normal.get_editor_property("code") != GRASS_NORMAL_HLSL:
        raise RuntimeError("Regenerated M_EIGrass normal graph does not match its source")
    wpo = MEL.get_material_property_input_node(m, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if not isinstance(wpo, unreal.MaterialExpressionPreviousFrameSwitch):
        raise RuntimeError("Regenerated M_EIGrass is missing its rendered-frame WPO switch")
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("M_EIGrass shader compilation failed: " + "; ".join(errors))
    if not ASSETS.save_loaded_asset(m):
        raise RuntimeError("Failed to save regenerated M_EIGrass")
    unreal.log(f"EI_ASSETS grass-only created {m.get_path_name()}")


# CL-174 (object_water.gd): the stst101 fountain's pool00 basin under gfx_water, opaque (the remake's alpha 1) in the
# fixed teal body (ei::water::PoolTint, sRGB 0.12 0.38 0.36) with the water's two drifting ripple layers at ripple
# 0.65 (WATER_RIPPLE_HLSL's 0.055 / 0.13 per metre, weights 0.6 / 0.4, gain 0.35) and no vertex waves; the engine
# reflects the sky and the scene. AEIMapActor gives it the water's RippleA / RippleB.
BASIN_RIPPLE_HLSL = """
float2 q = P.xy / 100.0;
float3 na = Texture2DSample(RippleA, RippleASampler, q * 0.055 + float2(0.010, 0.006) * T).xyz * 2.0 - 1.0;
float3 nb = Texture2DSample(RippleB, RippleASampler, q * 0.13 + float2(-0.008, 0.012) * T).xyz * 2.0 - 1.0;
float2 s = (na.xy * 0.6 + nb.xy * 0.4) * 0.35 * Ripple;
return normalize(float3(-s.x, -s.y, 1.0));
"""


def basin_water():
    m = fresh_material("M_EIBasinWater")
    m.set_editor_property("tangent_space_normal", False)
    m.set_editor_property("two_sided", True)
    normal = custom_node(m, BASIN_RIPPLE_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
        "P": (MEL.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -900, 0), ""),
        "T": (MEL.create_material_expression(m, unreal.MaterialExpressionTime, -900, 100), ""),
        "RippleA": (noise_texture(m, "RippleA", -900, 200), ""), "RippleB": (noise_texture(m, "RippleB", -900, 300), ""),
        "Ripple": (constant(m, 0.65, -900, 400), "")}, -500, 200, "EI basin water ripples")
    MEL.connect_material_property(normal, "", unreal.MaterialProperty.MP_NORMAL)
    lin = lambda c: c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
    tint = MEL.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -500, 0)
    tint.set_editor_property("constant", unreal.LinearColor(lin(0.12), lin(0.38), lin(0.36), 1.0))
    MEL.connect_material_property(tint, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(constant(m, 0.08, -500, 400), "", unreal.MaterialProperty.MP_ROUGHNESS)
    return m


def water_ssr(base):
    # M_EIWaterSSR: M_EIWater (saved) with translucency screen-space reflections, for
    # gfx_water_reflections Natural and Mirror. A material's SSR is a static switch, not a
    # parameter, so the map swaps between the two (AEIMapActor::SetWaterScreenSpaceReflections).
    path = f"{FOLDER}/M_EIWaterSSR"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    m = ASSETS.duplicate_loaded_asset(base, path)
    if not m:
        raise RuntimeError("Failed to duplicate M_EIWater for screen-space reflections")
    m.set_editor_property("screen_space_reflections", True)
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("M_EIWaterSSR shader compilation failed: " + "; ".join(errors))
    if not ASSETS.save_loaded_asset(m):
        raise RuntimeError("Failed to save regenerated M_EIWaterSSR")
    return m


def water_materials_only():
    weather = unreal.load_asset(WEATHER)
    if not isinstance(weather, unreal.MaterialParameterCollection):
        raise RuntimeError("Water regeneration requires the existing MPC_EIWeather")
    m = water(weather)
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("M_EIWater shader compilation failed: " + "; ".join(errors))
    if not ASSETS.save_loaded_asset(m):
        raise RuntimeError("Failed to save regenerated M_EIWater")
    ssr = water_ssr(m)
    unreal.log(f"EI_ASSETS water-only created {m.get_path_name()} and {ssr.get_path_name()}")
    basin = basin_water()
    errors = MEL.recompile_material(basin)
    if errors:
        raise RuntimeError("M_EIBasinWater shader compilation failed: " + "; ".join(errors))
    if not ASSETS.save_loaded_asset(basin):
        raise RuntimeError("Failed to save regenerated M_EIBasinWater")
    unreal.log(f"EI_ASSETS water-only created {basin.get_path_name()}")


def figure_materials():
    global GROUND_RVT
    GROUND_RVT = ground_rvt()
    collection = wind_collection()
    for m in (figure("M_EIFigure", False), figure("M_EIFigureMasked", True), figure("M_EIFigureFoliage", True, collection),
              figure("M_EIFigureCulled", False, one_sided=True), figure("M_EIFigureMaskedCulled", True, one_sided=True),
              figure("M_EIFigureStealth", False, stealth=True),
              figure("M_EIFigureFade", False, fade=True), figure("M_EIFigureMaskedFade", True, fade=True),
              figure("M_EIFigureFoliageFade", True, collection, fade=True),
              figure("M_EIFigureFoliageStill", True, collection, still=True),
              figure("M_EIFigureFoliageStillFade", True, collection, fade=True, still=True), figure_wisp()):
        errors = MEL.recompile_material(m)
        if errors:
            raise RuntimeError(f"{m.get_path_name()} shader compilation failed: {errors}")
        if not ASSETS.save_loaded_asset(m):
            raise RuntimeError(f"Failed to save {m.get_path_name()}")
        unreal.log(f"EI_ASSETS created {m.get_path_name()}")


def main():
    if not ASSETS.does_directory_exist(FOLDER):
        ASSETS.make_directory(FOLDER)
    collection = wind_collection()
    ASSETS.save_loaded_asset(collection)
    weather = weather_collection()
    ASSETS.save_loaded_asset(weather)
    figure_materials()
    for m in (terrain(weather), arena_surround(), water(weather), arena_filmic(), pt_tonemap(), outline(), sky(), cloud_sheet_shadow(), particle("M_EIParticle", False), particle("M_EIParticleAdd", True), particle("M_EIParticleThrough", False, True), decal(), rain_snow(), sand_streaks(), heat_haze(), halo(), grass(collection), lightning(),
              waterfall(), water_spray(), water_mist(), ambient_particles(), far_grass(collection),
              border_fog(), figure_unlit(), figure_unlit("M_EIFigureItemUnlit", True), basin_water()):
        MEL.recompile_material(m)
        ASSETS.save_loaded_asset(m)
        unreal.log(f"EI_ASSETS created {m.get_path_name()}")
    # The modal backdrop (the main menu's Game setup).
    m = dim()
    MEL.recompile_material(m)
    ASSETS.save_loaded_asset(m)
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")
    # The options' brightness / contrast / gamma ramp.
    m = gamma()
    MEL.recompile_material(m)
    ASSETS.save_loaded_asset(m)
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")
    # The selection's triangle (option select_type).
    m = selection()
    MEL.recompile_material(m)
    ASSETS.save_loaded_asset(m)
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")
    # CL-546: the ambient fish.
    m = fish_material()
    MEL.recompile_material(m)
    ASSETS.save_loaded_asset(m)
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")
    # gfx_water_reflections Natural / Mirror: the saved M_EIWater with screen-space reflections.
    m = water_ssr(unreal.load_asset(f"{FOLDER}/M_EIWater"))
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")
    arena_ui_materials()
    terrain_mound()
    cloud_material()
    level = "/Game/Maps/EIProto"
    subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not ASSETS.does_asset_exist(level):
        subsystem.new_level(level)
        unreal.log(f"EI_ASSETS created {level}")
    else:
        subsystem.load_level(level)
    # Play mode: Unreal spawns runtime navigation data only inside navigation
    # bounds. One volume covers the largest original map (512 m); the navmesh
    # is dynamic and generated around the units' invokers.
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    if not [a for a in actors.get_all_level_actors() if isinstance(a, unreal.NavMeshBoundsVolume)]:
        volume = actors.spawn_actor_from_class(unreal.NavMeshBoundsVolume, unreal.Vector(25600, -25600, 0))
        volume.set_actor_scale3d(unreal.Vector(300, 300, 200))  # the default brush is 200 units wide
        origin, extent = volume.get_actor_bounds(False)
        unreal.log(f"EI_ASSETS navigation bounds {origin} {extent}")
    subsystem.save_current_level()


if unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "EIArenaUiMaterialsOnly"):
    arena_ui_materials()
elif unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "EITerrainMaterialOnly"):
    weather = unreal.load_asset(WEATHER)
    if not isinstance(weather, unreal.MaterialParameterCollection):
        raise RuntimeError("Terrain regeneration requires the existing MPC_EIWeather")
    m = terrain(weather)
    errors = MEL.recompile_material(m)
    if errors or not ASSETS.save_loaded_asset(m):
        raise RuntimeError(f"Could not rebuild terrain material: {errors}")
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")
    terrain_mound()
elif unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "EILandShadowOnly"):
    m = cloud_sheet_shadow()
    errors = MEL.recompile_material(m)
    if errors or not ASSETS.save_loaded_asset(m):
        raise RuntimeError(f"Could not rebuild local land shadow material: {errors}")
    unreal.log(f"EI_ASSETS created {m.get_path_name()}")
elif unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "EIGrassMaterialOnly"):
    grass_material_only()
elif unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "EIWaterMaterialsOnly"):
    water_materials_only()
elif unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "EIOutlineMaterialOnly"):
    outline_material_only()
elif unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "EIFigureMaterialsOnly"):
    figure_materials()
else:
    main()
