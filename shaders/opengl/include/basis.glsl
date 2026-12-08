/// Two unit vectors across unit @p n, so that (t, b, n) is a right-handed frame. Their turn about @p n is arbitrary: only for what is symmetric about it.
void basisAcross(vec3 n, out vec3 t, out vec3 b) {
    t = normalize(cross(abs(n.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), n));
    b = cross(n, t);
}
