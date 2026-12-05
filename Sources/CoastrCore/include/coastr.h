// Coastr core: turns a 2D picture into a printable 3D plate with raised (emboss) or cut-in (deboss) artwork.
// Plain C interface so it can be called from Swift. All lengths are millimetres.
#ifndef COASTR_H
#define COASTR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// shape: 0 circle, 1 square, 2 rounded square, 3 rectangle, 4 hexagon
typedef struct CoastrParams {
    int32_t shape;
    double width;        // circle diameter, square side, rectangle width, hexagon across flats
    double height;       // rectangle only
    double corner_radius;  // rounded square only
    double base;         // plate thickness
    double relief;       // raised height (emboss) or cut depth (deboss)
    int32_t emboss;      // 1 = raised artwork, 0 = cut-in artwork
    int32_t mirror;      // 1 = mirror the artwork left/right (for stamps)
    int32_t invert;      // 1 = swap dark and light
    double threshold;    // 0...1, ink above this value counts as artwork
    double margin;       // distance between artwork and plate edge
    int32_t handle;      // 1 = add a stamp handle (model is turned over: artwork on the bed, handle up)
    double handle_diameter;
    double handle_height;
    double nozzle;       // nozzle diameter used for the fine-detail check
    double px_per_mm;    // sampling resolution of the artwork
    int32_t analyze;     // 1 = also run the fine-detail check
    double offset_x;     // artwork shift as seen in the preview: + is right (mm)
    double offset_y;     // artwork shift as seen in the preview: + is up (mm)
    double bevel;        // round-over radius on the artwork-side outer edge (0 = none). Limited to stay clear of the artwork.
} CoastrParams;

typedef struct CoastrInfo {
    double size_x, size_y, size_z;   // overall size of the finished model
    double margin_used;              // margin actually applied
    double relief_used;              // relief actually applied (deboss depth can be limited)
    double handle_diameter_used;
    double thin_art_pct;             // % of the artwork area narrower than the nozzle (-1 if not analysed)
    double thin_gap_pct;             // % of the gap area narrower than the nozzle (-1 if not analysed)
    int32_t contour_count;
    int32_t triangle_count;
    int32_t vertex_count;
    double bevel_used;               // round-over radius actually applied
    int32_t artwork_clipped;         // 1 = some artwork lies outside the edge margin and is cut off
} CoastrInfo;

typedef struct CoastrResult CoastrResult;

// Status codes returned by coastr_generate
#define COASTR_OK 0
#define COASTR_ERR_NO_ARTWORK 1
#define COASTR_ERR_BAD_PARAMS 2
#define COASTR_ERR_INTERNAL 3

void coastr_default_params(CoastrParams* p);

// Converts an 8-bit RGBA picture (row 0 = top, straight or premultiplied) to an "ink" field in 0...1,
// 1 = artwork. Pictures with transparency use the opacity, otherwise darkness. out_ink needs width*height floats.
int32_t coastr_ink_from_rgba(const uint8_t* rgba, int32_t width, int32_t height, float* out_ink);

// ink: width*height floats, row 0 = top. Returns a status code; on COASTR_OK *out_result must be freed.
int32_t coastr_generate(const float* ink, int32_t width, int32_t height, const CoastrParams* params,
                        CoastrResult** out_result);

void coastr_result_free(CoastrResult* r);
void coastr_result_info(const CoastrResult* r, CoastrInfo* info);
const float* coastr_result_vertices(const CoastrResult* r);     // x,y,z per vertex
const int32_t* coastr_result_triangles(const CoastrResult* r);  // 3 indices per triangle, counter-clockwise from outside

// Fills positions and normals for flat shading: 9 floats per triangle each (3 vertices x 3 components).
void coastr_result_flat_buffers(const CoastrResult* r, float* positions, float* normals);

// File export. Return 0 on success.
int32_t coastr_write_stl(const CoastrResult* r, const char* path);
int32_t coastr_write_obj(const CoastrResult* r, const char* path);
int32_t coastr_write_3mf(const CoastrResult* r, const char* path);

#ifdef __cplusplus
}
#endif

#endif
