
## Assignment 6

---

| **Question**                          | **Response**                                    |
| :---                                  | :---                                            |
| **Student Name**                      | Riley Berry                                     |
| **Compile/Run Instructions**          | "./editor" or "make clean && make && ./editor"  |
| **OS**                                | Linux (Windows 11 - WSL)                        |
| **Collaborators**                     | None                                            |
| **Additional Functionalties**         | None                                            |

---

### **References/Sources**                
- LearnOpenGL (Joey de Vries)
- https://learnopengl.com/
- The Math of Computer Graphics - TEXTURES and SAMPLERS
- https://www.youtube.com/watch?v=DuQDx0ZIxa8
- Ray Tracing in One Weekend Series
- https://raytracing.github.io/

---

### **Render Time Comparison:**

| **Statistic**               | **Result**     |
| :---                        | :---           |
| **Face count**              | 82,614         |
| **Pixel count**             | 2,073,600      |
| **Aspect ratio**            | 16:9           |
| **Resolution**              | 1920x1080p     |
| **raycast time(BVH)**       | 5 min, 2 sec   |
| **BVH render time**         | 47 min, 25 sec | 
| **Bruteforce render time**  | ~310 hrs       |
| **Performance ratio**       | ~1:393.4       |

---

### **Why transmittance() cannot be implemented in terms of occluded():**

The transmittance() function can't use occluded() because occluded() stops at the first hit and only returns a true or false boolean. That treats semi-transparent objects like they are completely solid. To handle transparent shadows properly, transmittance() has to keep traversing the ray to multiply the transparency of every surface it passes through—including both the entry and exit points of closed objects—until it hits something opaque or reaches the light.

---

### **Shadow Acne:**

The term "shadow acne" is used to describe a common computer graphics bug where surfaces are peppered with black dots breaking the illusion of realistic lighting. In ray tracing it is commonly caused by floating point rounding errors, IEEE C++ floats have a limited set of representable numbers, they struggle the most with hyper-specific numbers with many digits because the Mantissa approximation becomes less and less accurate. The real issue crawls out of the woodwork once we start working with random numbers(or psuedo random), because generated random floats may be too detailed such that if a generated float is really really close to zero IEEE floats will be incapable or accurately representing so an implicit rounding to zero will happens. So, let's say we have a ray that hits a sphere at some point P. That point P could have hyper specific coordinates with many digits, if any of our coordinate components were too specific they might get rounded. Thus we are left with an inaccurate point P. Our new point could easily be nudged inside of the object who's surface it was on. Then if we create a new ray(for bouncing) and start it at our bad P point, the outgoing ray will inevitably hit and probly get stuck(if face culling is off) inside of the object. Eventually when it hits the bounce depth it will return black(because there is no light in the object), recursion will finish and the pixel looking at that point P on the sphere will be a black dot as a result.

I followed the "Ray Tracing in Once Weekend" approach to fix this issue. I made it so that my ray intersection code checks for intersections very close to the ray's origin and ignores them. 

---

### **Why the recursion-depth check must occur before casting the first reflection ray, and what visual result would occur if the check were performed afterward:**

Checking the recursion-depth before casting the first reflection ray prevents the error of infinite bounces. If this check were performed after a ray is created then for one, it would be a huge space leak and probably lead to a stack overflow(it would crash and not render), two it could visually look exactly the same just with worse performance, three any other bugs suck as washed out reflections or blacked out colors, none of which are desired.

---

### **Known Issues::**
I had to halt the bruteforce raytrace render mid-progress because it became infeasable to finish on my laptop in a timely manner. I ended up doing the math and wrote my best appoximation based on the percent of the render that had finished.

---

### **Feedback:**

None.
