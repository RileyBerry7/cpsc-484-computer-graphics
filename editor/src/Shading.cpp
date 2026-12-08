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

    const float EPSILON = settings.shadowBias;
    const Material& mat = hit.shape->getMaterial();

    glm::vec3 V = glm::normalize(-ray.direction); // View vector pointing toward camera/ray origin
    glm::vec3 N = glm::normalize(hit.normal);

    // Orient geometric normal toward the viewer's side of the surface for secondary ray offsets
    glm::vec3 geoN = glm::dot(hit.geoNormal, V) > 0.0f ? hit.geoNormal : -hit.geoNormal;

    // -------------------------------------------------------------------------
    // 1. Base Albedo / Surface Color (with Texture Lookup if applicable)
    // -------------------------------------------------------------------------
    glm::vec3 baseColor = hit.shape->getBaseColor();
    if (hit.hasTexCoords && !mat.texturePath.empty()) {
        const Texture* tex = TextureCache::get(mat.texturePath);
        if (tex != nullptr && tex->valid()) {
            baseColor *= tex->sample(hit.uv.x, hit.uv.y);
        }
    }


    // -------------------------------------------------------------------------
    // 2. Stage 1 & Stage 2: Direct Illumination & Shadows
    // -------------------------------------------------------------------------
    glm::vec3 directColor(0.0f);
    bool isRayTrace = (settings.mode == RayTraceSettings::Mode_RayTrace);

    for (const auto& light : scene.getLights()) {
        LightGeometry geom = lightGeometry(light, hit.point);
        float reach = 1.0f;

        if (isRayTrace && settings.shadows) {
            Ray shadowRay(hit.point + geoN * EPSILON, geom.direction);

            if (settings.transparentShadows) {
                reach = scene.transmittance(shadowRay, EPSILON, geom.distance - EPSILON, hit.shape);
            } else {
                bool blocked = scene.occluded(shadowRay, EPSILON, geom.distance - EPSILON, hit.shape);
                reach = blocked ? 0.0f : 1.0f;
            }
        }

        // Accumulate ambient, diffuse, and specular contributions, scaled by attenuation
        glm::vec3 contrib = phongContribution(
            light, mat, baseColor, N, V, geom.direction, reach
        );
        directColor += contrib * geom.attenuation;
    }

    // In Ray Cast mode or if max bounce depth is reached, return direct lighting only
    if (!isRayTrace || depth >= settings.maxDepth) {
        return directColor;
    }

    // -------------------------------------------------------------------------
    // 3. Stage 3: Secondary Rays (Reflection & Refraction)
    // -------------------------------------------------------------------------
    float kr = mat.reflectivity;
    float transparency = mat.transparency;

    glm::vec3 reflColor(0.0f);
    glm::vec3 refrColor(0.0f);

    bool doReflect = settings.reflections && (kr > 0.0f || (settings.refractions && transparency > 0.0f));
    bool doRefract = settings.refractions && (transparency > 0.0f);

    // --- Reflection Ray ---
    if (doReflect) {
        glm::vec3 reflDir = glm::normalize(glm::reflect(glm::normalize(ray.direction), N));
        Ray reflRay(hit.point + geoN * EPSILON, reflDir);

        Hit reflHit;
        if (scene.intersect(reflRay, EPSILON, std::numeric_limits<float>::max(), reflHit)) {
            reflColor = shade(reflHit, reflRay, depth + 1);
        } else {
            reflColor = settings.background;
        }
    }

    // --- Refraction Ray (Transparent Materials) ---
    if (doRefract) {
        glm::vec3 I = glm::normalize(ray.direction);
        glm::vec3 refrN = N;
        float n1 = 1.0f;                   // Air
        float n2 = mat.indexOfRefraction;  // Material index of refraction
        float cosTheta = glm::dot(-I, refrN);

        // If cosTheta < 0 (or hit.backface is true), the ray is exiting the object into air
        if (cosTheta < 0.0f) {
            cosTheta = -cosTheta;
            refrN = -refrN;
            std::swap(n1, n2);
        }

        float eta = n1 / n2;
        glm::vec3 refrDir = glm::refract(I, refrN, eta);

        // Check for Total Internal Reflection (glm::refract returns zero vector)
        if (glm::length(refrDir) > 0.0f) {
            // Offset into the side the refracted ray is traveling
            glm::vec3 refrGeoN = glm::dot(hit.geoNormal, refrDir) > 0.0f ? hit.geoNormal : -hit.geoNormal;
            Ray refrRay(hit.point + refrGeoN * EPSILON, glm::normalize(refrDir));

            Hit refrHit;
            if (scene.intersect(refrRay, EPSILON, std::numeric_limits<float>::max(), refrHit)) {
                refrColor = shade(refrHit, refrRay, depth + 1);
            } else {
                refrColor = settings.background;
            }

            // Use Schlick's approximation to blend reflection and transmission
            float fresnel = schlick(cosTheta, n1, n2);
            float effectiveKr = settings.reflections ? std::max(kr, fresnel) : 0.0f;

            glm::vec3 transPart = refrColor * (1.0f - effectiveKr) + reflColor * effectiveKr;
            return directColor * (1.0f - transparency) + transPart * transparency;
        } else {
            // Total internal reflection: all transparent energy reflects
            return directColor * (1.0f - transparency) + reflColor * transparency;
        }
    }

    // --- Opaque Reflective Surface Blending ---
    if (settings.reflections && kr > 0.0f) {
        return directColor * (1.0f - kr) + reflColor * kr;
    }

    return directColor;
}
  
