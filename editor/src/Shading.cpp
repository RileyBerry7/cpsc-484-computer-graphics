// =============================================================================
// RayTracer::shade -- the Whitted shading model
// =============================================================================
// Split out of RayTracer.cpp deliberately. That file keeps everything that is
// always given: begin/step/cancel, the scanline loop and its time budget, the
// preview texture, image saving. This file holds only shade(), which is the
// student's work: direct lighting, shadow rays, reflection, refraction and the
// recursion that ties them together.
//
// The split is what makes a per-topic solution library possible: the unit the
// linker can swap is a whole translation unit, so the swappable code has to
// live in a file of its own. See SOLUTION-LIBRARIES.md and ASSIGNMENTS.md.
//
// NOTE FOR THE INSTRUCTOR: this is the largest spoiler risk in the course --
// 15% of the grade with a complete reference implementation in the repo. Ray
// triangle intersection and BVH traversal are still in BVH.cpp and are NOT
// covered by this topic; if they are meant to be part of the assignment they
// need a topic of their own. See ASSIGNMENTS.md, A6.

#include "RayTracer.h"
#include "Lighting.h"
#include "TextureCache.h"

#include "Shape.h"
#include "SceneLight.h"

#include <cmath>
#include <algorithm>

namespace {

// Schlick's approximation of the Fresnel reflectance.
float schlick(float cosTheta, float n1, float n2) {
    float r0 = (n1 - n2) / (n1 + n2);
    r0 = r0 * r0;
    float m = 1.0f - cosTheta;
    return r0 + (1.0f - r0) * m * m * m * m * m;
}

} // namespace

glm::vec3 RayTracer::shade(const Hit& hit, const Ray& ray, int depth) const {
    // TODO: (raytracer): the Whitted shading model: direct light, shadows, reflection, refraction
    // Return the colour seen along `ray` where it met the surface `hit`.
    // Build it in this order; each step is a checkpoint that renders.
    const float bias = settings.shadowBias;
    const Material& mat = hit.shape->getMaterial();

    // Orient geometric normal onto the viewer's side for safe ray offsets
    glm::vec3 geoNormal = (glm::dot(ray.direction, hit.geoNormal) < 0.0f)
                        ? hit.geoNormal
                        : -hit.geoNormal;

    // Determine surface base color (textured if available, otherwise solid albedo)
    glm::vec3 baseColor = hit.shape->getBaseColor();
    if (hit.hasTexCoords && !mat.texturePath.empty()) {
        const Texture* tex = TextureCache::get(mat.texturePath);
        if (tex && tex->valid()) {
            baseColor *= tex->sample(hit.uv.x, hit.uv.y);
        }
    }

    bool isRayTrace = (settings.mode == RayTraceSettings::Mode_RayTrace);
   
    // 1. DIRECT LIGHT. For every light in the scene, work out its geometry
    //    and add its Phong contribution. lightGeometry() and
    //    phongContribution() are YOUR functions from the lighting topic --
    //    this is where they get used in anger. Getting only this far gives
    //    a lit, shadowless, matte image, which is a correct ray CASTER.
    glm::vec3 color(0.0f);
    glm::vec3 viewDir = glm::normalize(-ray.direction);

    for (const SceneLightSample& light : scene.getLights()) {
        LightGeometry geom = lightGeometry(light, hit.point);

        // 2. SHADOWS (Mode_RayTrace only)
        float reach = 1.0f;
        if (isRayTrace && settings.shadows) {
            Ray shadowRay(hit.point + geoNormal * bias, geom.direction);
            float maxDist = geom.distance - bias;

            if (settings.transparentShadows) {
                reach = scene.transmittance(shadowRay, bias, maxDist, hit.shape);
            } else {
                reach = scene.occluded(shadowRay, bias, maxDist, hit.shape) ? 0.0f : 1.0f;
            }
        }

        // 1. DIRECT LIGHTING (attenuation is applied by caller per Lighting.h)
        glm::vec3 contrib = phongContribution(light, mat, baseColor, hit.normal,
                                              viewDir, geom.direction, reach);
        color += contrib * geom.attenuation;
    }

    // Stop before secondary bounces if we are in ray cast mode or out of bounce budget
    if (!isRayTrace || depth <= 0) {
        return color;
    }

    // 2. SHADOWS. One shadow ray per light, towards it, out to the light's
    //    distance. Pass the result in as phongContribution's `reach`.
    //    Use transmittance() rather than occluded() so glass casts a soft
    //    shadow instead of a brick's.
    //
    // 3. REFLECTION AND REFRACTION. Recurse, then blend with the Fresnel
    //    term (schlick() above is given). Reflected colour must be BLENDED
    //    with the surface by its reflectivity, not substituted for it: a
    //    30%-reflective object is not a mirror.

    float reflectivity = settings.reflections ? mat.reflectivity : 0.0f;
    float transparency = settings.refractions ? mat.transparency : 0.0f;

    // Trace reflection ray
    glm::vec3 reflectColor(0.0f);
    if (reflectivity > 0.0f || transparency > 0.0f) {
        glm::vec3 reflectDir = glm::normalize(glm::reflect(ray.direction, hit.normal));
        Ray reflectRay(hit.point + geoNormal * bias, reflectDir);
        reflectColor = traceRay(reflectRay, depth - 1);
    }

    // Handle dielectric refraction + Fresnel blend
    if (transparency > 0.0f) {
        bool entering = glm::dot(ray.direction, hit.geoNormal) < 0.0f;
        float n1 = entering ? 1.0f : mat.indexOfRefraction;
        float n2 = entering ? mat.indexOfRefraction : 1.0f;

        // hit.normal is already flipped to oppose ray.direction
        glm::vec3 refractNormal = hit.normal;

        float eta = n1 / n2;
        float cosTheta = std::min(glm::dot(-ray.direction, refractNormal), 1.0f);
        float sin2Theta = eta * eta * (1.0f - cosTheta * cosTheta);

        glm::vec3 refractColor(0.0f);
        float fresnel = 1.0f; // Total internal reflection falls back to 100% reflection

        if (sin2Theta <= 1.0f) {
            fresnel = schlick(cosTheta, n1, n2);
            glm::vec3 refractDir = glm::normalize(glm::refract(ray.direction, refractNormal, eta));
            // Offset through the surface along -geoNormal so the ray enters/exits cleanly
            Ray refractRay(hit.point - geoNormal * bias, refractDir);
            refractColor = traceRay(refractRay, depth - 1);
        }

        glm::vec3 glassColor = glm::mix(refractColor, reflectColor, fresnel);
        color = glm::mix(color, glassColor, transparency);

    // Handle opaque glossy/metallic reflection blend
    } else if (reflectivity > 0.0f) {
        color = glm::mix(color, reflectColor, reflectivity);
    }

    return color;
   
    // STEPS 2 AND 3 ARE Mode_RayTrace ONLY. A ray caster shoots primary
    // rays and nothing else -- no shadow rays either -- so its output must
    // not change when the shadow/reflection/refraction toggles move. The
    // grader checks exactly that, and separately that the two modes do not
    // produce the same image. Each of the three also has its own settings
    // flag to respect on top of the mode.
    //
    // TEST `depth` BEFORE casting the first secondary ray, not after. The
    // budget is meant to be spendable down to zero, and the grader checks
    // that maxDepth = 0 renders identically to reflections turned off.
    //
    // OFFSET EVERY SECONDARY RAY ALONG hit.geoNormal, THE GEOMETRIC NORMAL,
    // oriented onto the viewer's side -- not along hit.normal. The
    // interpolated shading normal is the obvious choice and is subtly
    // wrong: near a silhouette it can lie almost in the triangle's plane,
    // so the nudge slides along the face instead of clearing it, and the
    // ray re-hits the surface it just left. That is what surface acne is.
}
