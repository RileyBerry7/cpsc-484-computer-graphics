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
 
    if (!hit.shape) return settings.background;

    const float bias = settings.shadowBias;
    const Material& mat = hit.shape->getMaterial();

    // Ensure normals and ray direction are valid unit vectors
    glm::vec3 rayDir = glm::normalize(ray.direction);
    glm::vec3 n = (glm::dot(hit.normal, hit.normal) > 0.0f)
                ? glm::normalize(hit.normal)
                : glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 rawGeo = (glm::dot(hit.geoNormal, hit.geoNormal) > 0.0f)
                     ? glm::normalize(hit.geoNormal)
                     : n;

    // Orient geometric normal onto the viewer's side for safe ray offsets
    glm::vec3 geoNormal = (glm::dot(rayDir, rawGeo) < 0.0f) ? rawGeo : -rawGeo;

    // Determine surface base color and ensure it is in [0, 1] range
    glm::vec3 baseColor = hit.shape->getBaseColor();
    if (baseColor.r > 1.0f || baseColor.g > 1.0f || baseColor.b > 1.0f) {
        baseColor /= 255.0f;
    }

    if (hit.hasTexCoords && !mat.texturePath.empty()) {
        const Texture* tex = TextureCache::get(mat.texturePath);
        if (tex && tex->valid()) {
            glm::vec3 texColor = tex->sample(hit.uv.x, hit.uv.y);
            if (texColor.r > 1.0f || texColor.g > 1.0f || texColor.b > 1.0f) {
                texColor /= 255.0f;
            }
            baseColor *= texColor;
        }
    }

    bool isRayTrace = (settings.mode == RayTraceSettings::Mode_RayTrace);

    // 1. DIRECT LIGHTING & 2. SHADOWS
    glm::vec3 color(0.0f);
    glm::vec3 viewDir = -rayDir;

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

        // 1. DIRECT LIGHTING (attenuation applied by caller per Lighting.h)
        float atten = std::isfinite(geom.attenuation) ? geom.attenuation : 1.0f;
        glm::vec3 contrib = phongContribution(light, mat, baseColor, n,
                                              viewDir, geom.direction, reach);
        color += contrib * atten;
    }

    // Stop before secondary bounces if we are in ray cast mode or out of bounce budget
    if (!isRayTrace || depth <= 0) {
        return glm::clamp(color, 0.0f, 1.0f);
    }

    // 3. REFLECTION AND REFRACTION
    float reflectivity = settings.reflections ? mat.reflectivity : 0.0f;
    float transparency = settings.refractions ? mat.transparency : 0.0f;

    glm::vec3 reflectColor(0.0f);
    if (reflectivity > 0.0f || transparency > 0.0f) {
        glm::vec3 reflectDir = glm::normalize(glm::reflect(rayDir, n));
        Ray reflectRay(hit.point + geoNormal * bias, reflectDir);
        reflectColor = traceRay(reflectRay, depth - 1);
    }

    if (transparency > 0.0f) {
        bool entering = glm::dot(rayDir, rawGeo) < 0.0f;
        float n1 = entering ? 1.0f : mat.indexOfRefraction;
        float n2 = entering ? mat.indexOfRefraction : 1.0f;

        float eta = n1 / n2;
        float cosTheta = std::min(glm::dot(-rayDir, n), 1.0f);
        float sin2Theta = eta * eta * (1.0f - cosTheta * cosTheta);

        glm::vec3 refractColor(0.0f);
        float fresnel = 1.0f;

        if (sin2Theta <= 1.0f) {
            fresnel = schlick(cosTheta, n1, n2);
            glm::vec3 refractDir = glm::normalize(glm::refract(rayDir, n, eta));
            Ray refractRay(hit.point - geoNormal * bias, refractDir);
            refractColor = traceRay(refractRay, depth - 1);
        }

        glm::vec3 glassColor = glm::mix(refractColor, reflectColor, fresnel);
        color = glm::mix(color, glassColor, transparency);
    } else if (reflectivity > 0.0f) {
        color = glm::mix(color, reflectColor, reflectivity);
    }

    // Strip any NaNs and clamp to valid [0, 1] output range
    if (!std::isfinite(color.r)) color.r = 0.0f;
    if (!std::isfinite(color.g)) color.g = 0.0f;
    if (!std::isfinite(color.b)) color.b = 0.0f;

    return glm::clamp(color, 0.0f, 1.0f);
}
