#version 450
// Agrandit l'image du jeu sur la puce. Modes : 0 = pixels nets, 1 = net + lissé, 2 = lignes de télé, 3 = CRT.
// CRT : faisceau gaussien par ligne du jeu (plus épais sur les couleurs claires), masque à bandes RGB,
// léger bombé de l'écran et coins arrondis, un peu de lueur.
layout(set = 0, binding = 0) uniform sampler2D jeu;
layout(push_constant) uniform P { vec4 rect; vec4 info; vec4 tex; } pc;   // rect = x0, y0, largeur, hauteur ; info = mode, largeur et hauteur du jeu ; tex = taille de l'image sur la puce (le jeu en occupe le coin haut gauche)
layout(location = 0) out vec4 couleur;

vec3 lin(vec3 c) { return c * c; }                  // gamma 2 : assez juste et rapide
vec3 srgb(vec3 c) { return sqrt(max(c, 0.0)); }

vec3 pixelNet(vec2 p, vec2 taille) {                  // net + lissé : bords adoucis sur un pixel d'écran
    vec2 bord = floor(p + 0.5);
    vec2 d = fwidth(p);
    p = bord + clamp((p - bord) / d, -0.5, 0.5);
    return texture(jeu, p / pc.tex.xy).rgb;
}

vec3 crt(vec2 uv, vec2 taille) {
    // bombé : coordonnées déformées vers les bords
    vec2 c = uv * 2.0 - 1.0;
    c *= 1.0 + 0.035 * dot(c, c) * vec2(0.6, 1.0);
    uv = c * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return vec3(0.0);
    vec2 coin = min(uv, 1.0 - uv) * vec2(taille.x / taille.y, 1.0);
    float arrondi = clamp(min(coin.x, coin.y) * 60.0, 0.0, 1.0);

    vec2 p = uv * taille;
    float y = p.y - 0.5;
    float y0 = floor(y);
    float f = y - y0;
    // deux lignes du jeu voisines, lissées en largeur (net + lissé) puis faisceau gaussien en hauteur
    float x = p.x;
    vec3 a = lin(pixelNet(vec2(x, y0 + 0.5), taille));
    vec3 b = lin(pixelNet(vec2(x, y0 + 1.5), taille));
    vec3 la = mix(vec3(0.30), vec3(0.55), sqrt(a));   // largeur du faisceau selon la luminosité
    vec3 lb = mix(vec3(0.30), vec3(0.55), sqrt(b));
    vec3 wa = exp(-(f * f) / (2.0 * la * la));
    vec3 wb = exp(-((1.0 - f) * (1.0 - f)) / (2.0 * lb * lb));
    vec3 col = a * wa + b * wb;
    col *= 1.45;                                       // compense l'assombrissement des lignes

    // masque à bandes RGB (grille d'ouverture), 3 pixels d'écran
    float m = mod(floor(gl_FragCoord.x), 3.0);
    vec3 masque = vec3(0.80);
    if (m < 1.0) masque.r = 1.10; else if (m < 2.0) masque.g = 1.10; else masque.b = 1.10;
    col *= masque;
    // lueur : un peu de l'image floue ajoutée
    vec3 flou = lin(texture(jeu, uv * taille / pc.tex.xy).rgb);
    col += flou * 0.08;
    return srgb(col) * arrondi;
}

void main() {
    vec2 uv = (gl_FragCoord.xy - pc.rect.xy) / pc.rect.zw;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) { couleur = vec4(0.0, 0.0, 0.0, 1.0); return; }
    vec2 taille = pc.info.yz;
    int mode = int(pc.info.x + 0.5);
    vec3 c;
    if (mode == 3) c = crt(uv, taille);
    else {
        vec2 p = uv * taille;
        if (mode == 0) c = texture(jeu, (floor(p) + 0.5) / pc.tex.xy).rgb;
        else c = pixelNet(p, taille);
        if (mode == 2) c *= mix(0.55, 1.0, sin(fract(p.y) * 3.14159265));
    }
    couleur = vec4(c, 1.0);
}
