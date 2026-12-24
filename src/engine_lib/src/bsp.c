#include <bsp.h>

#include <stdlib.h>
#include <string.h>
#include <game/collision.h>
#include <shape/plane_shape.h>
#include <math/vec3.h>
#include <math/vec4.h>
#include <math/mat4.h>
#include <math/math_funcs.h>
#include <io/log.h>

/* because currently we only have cubes in the BSP */
#define PLANE_COUNT_IN_COLLISION 6

typedef struct te_bsp_ray_cast_context {
    te_vec3 hit_pos;
    te_vec3 out_hit_normal;

    unsigned short node_idx;
    unsigned short nodes_left;
} te_bsp_ray_cast_context;

/* struct to hold temporary data used during the BSP generation */
typedef struct te_bsp_collision_info {
    te_plane_shape planes_world[PLANE_COUNT_IN_COLLISION];
} te_bsp_collision_info;

/* struct to hold temporary data used during the BSP generation */
typedef struct te_bsp_plane_info {
    unsigned short collision_idx;
    unsigned char plane_idx;
} te_bsp_plane_info;

/* node of a generated BSP */
typedef struct te_bsp_node {
    /* plane in world space */
    te_plane_shape plane_world;

    /* index of the collision that this node's plane was taken from */
    unsigned short collision_idx;

    /* each node has 2 child branches (recursive), in the array of nodes
     * all nodes after this node but before front child idx are nodes behind of this node's plane
     * all nodes after front child idx are nodes in front of this node's plane, this goes recursively
     * so the parent defines node count and in case there are no nodes behind and/or in front, child node count
     * is determined from the parent */
    unsigned short front_child_idx;
} te_bsp_node;

struct te_bsp {
    te_collision** collisions;
    te_bsp_node* nodes;

    /* reused on each ray cast */
    te_bsp_ray_cast_context ray_cast_ctx;

    unsigned short collision_count;
    unsigned short collision_capacity;

    unsigned short node_count;
#if defined(ENGINE_DEBUG_TOOLS)
    unsigned short max_depth;
#endif

    bool outdated;
};

te_bsp*
bsp_create(void) {
    te_bsp* bsp = malloc(sizeof(te_bsp));

    bsp->collisions = NULL;
    bsp->collision_count = 0;
    bsp->collision_capacity = 0;

    bsp->nodes = NULL;
    bsp->node_count = 0;
#if defined(ENGINE_DEBUG_TOOLS)
    bsp->max_depth = 0;
#endif

    bsp->outdated = false;

    return bsp;
}

void
bsp_destroy(te_bsp* bsp) {
    /* NOTE: do not check if some collisions were not unregistered
     * in case of world destruction we batch remove all left */

    free(bsp->collisions);
    free(bsp->nodes);

    free(bsp);
}

void
bsp_add_collision(te_bsp* bsp, te_collision* collision) {
    /* limiting to 4k although we can fit more just because it's very very unlikely that we reach it */
    /* WARNING: because we use short [-32k; 32k] as score and plane/collision index the actual limit is not that big */
    if (bsp->collision_count == 4000) {
        log_error(__FILE__, __LINE__, "bsp reached collision limit");
        abort();
    }

#if defined(DEBUG)
    {
        /* make sure we don't have this collision already added */
        unsigned int i;
        for (i = 0; i < bsp->collision_count; i++) {
            if (bsp->collisions[i] != collision) {
                continue;
            }
            log_error(__FILE__, __LINE__, "BSP already has the specified collision added");
            abort();
        }
    }
#endif

    if (bsp->collision_count == bsp->collision_capacity) {
        te_collision** c;

        bsp->collision_capacity += 256;

        c = malloc(sizeof(te_collision*) * bsp->collision_capacity);
        memcpy(c, bsp->collisions, sizeof(te_collision*) * bsp->collision_count);

        free(bsp->collisions);
        bsp->collisions = c;
    }

    bsp->collisions[bsp->collision_count] = collision;
    bsp->collision_count += 1;

    bsp->outdated = true;
}

void
bsp_remove_collision(te_bsp* bsp, te_collision* collision) {
    unsigned int i;
#if defined(DEBUG)
    bool found = false;
#endif
    for (i = 0; i < bsp->collision_count; i++) {
        if (bsp->collisions[i] != collision) {
            continue;
        }
#if defined(DEBUG)
        found = true;
#endif

        if (bsp->collision_count > 1u && i != bsp->collision_count - 1u) {
            bsp->collisions[i] = bsp->collisions[bsp->collision_count - 1];
        }
        bsp->collision_count -= 1;

        break;
    }
#if defined(DEBUG)
    if (!found) {
        log_error(
            __FILE__, __LINE__, "BSP can't find the specified collision added previously");
        abort();
    }
#endif

    bsp->outdated = true;
}

unsigned int
bsp_get_collision_count(te_bsp* bsp) {
    return bsp->collision_count;
}

static void
calc_world_mat(te_collision* collision, te_mat4 out_world) {
    te_mat4 mat1, mat2;
    te_vec3 pos;
    te_vec3 rot;
    te_vec3 scale;

    collision_get_position(collision, pos);
    collision_get_rotation(collision, rot);
    collision_get_scale(collision, scale);

    math_make_rotation_mat(rot, mat2);

    mat4_identity(mat1);
    mat4_set_scaling_part(mat1, scale);

    /* scale, rotate */
    mat4_mul(mat2, mat1, out_world);

    /* translate */
    mat4_identity(mat1);
    mat4_set_translation_part(mat1, pos);
    mat4_mul(mat1, out_world, out_world);
}

static te_bsp_plane_info*
score_next_child_node_plane(
    te_bsp* bsp, te_bsp_collision_info* cinfo, te_bsp_plane_info* pinfo_all,
    unsigned short parent_pinfo_idx, unsigned short* pinfo_count, bool behind) {
    te_plane_shape* parent_plane;
    te_bsp_plane_info* best_plane_info;
    unsigned short i, j;
    short best_score;

    parent_plane = &cinfo[pinfo_all[parent_pinfo_idx].collision_idx]
                        .planes_world[pinfo_all[parent_pinfo_idx].plane_idx];

    best_plane_info = NULL;
    best_score = 0xFF;

    for (i = 0; i < (*pinfo_count); i++) {
        te_plane_shape* other_plane;
        te_vec3 point;

        if (i == parent_pinfo_idx) {
            continue;
        }

        other_plane = &cinfo[pinfo_all[i].collision_idx].planes_world[pinfo_all[i].plane_idx];

        vec3_copy(other_plane->normal, point);
        vec3_muls(point, other_plane->distance, point);

        if (plane_shape_test_point(parent_plane, point) && behind) {
            int abs_score;
            short curr_score;
            te_plane_shape* curr_plane = other_plane;

            /* calculate plane's score, compare against others (not all) */
            curr_score = 0;
            for (j = 0; j < (*pinfo_count); j++) {
                if (j == parent_pinfo_idx || j == i) {
                    continue;
                }

                other_plane =
                    &cinfo[pinfo_all[j].collision_idx].planes_world[pinfo_all[j].plane_idx];

                vec3_copy(other_plane->normal, point);
                vec3_muls(point, other_plane->distance, point);

                if (plane_shape_test_point(parent_plane, point) && behind) {
                    curr_score += plane_shape_test_point(curr_plane, point) ? 1 : -1;
                }
            }

            abs_score = abs(curr_score);
            if (abs_score < best_score) {
                best_score = (short)abs_score;
                best_plane_info = &pinfo_all[i];
            }
        }
    }

    return best_plane_info;
}

static void
add_plane_to_bsp_recursive(
    te_bsp* bsp, te_bsp_collision_info* cinfo, te_bsp_plane_info* pinfo_all,
    unsigned short pinfo_idx, unsigned short* pinfo_count, unsigned short* node_idx
#if defined(ENGINE_DEBUG_TOOLS)
    ,
    unsigned short curr_depth
#endif
) {
    te_bsp_plane_info* pinfo = &pinfo_all[pinfo_idx];
    te_bsp_node* node = &bsp->nodes[*node_idx];
    (*node_idx) += 1;

#if defined(ENGINE_DEBUG_TOOLS)
    curr_depth += 1;
    if (bsp->max_depth < curr_depth) {
        bsp->max_depth = curr_depth;
    }
#endif

    node->plane_world = cinfo[pinfo->collision_idx].planes_world[pinfo->plane_idx];
    node->collision_idx = pinfo->collision_idx;
    node->front_child_idx = (*node_idx); /* init as no "behind" child nodes */

    /* remove this plane from further consideration */
    if ((*pinfo_count) > 1 && pinfo_idx != (*pinfo_count) - 1) {
        pinfo_all[pinfo_idx] = pinfo_all[(*pinfo_count) - 1];
    }
    (*pinfo_count) -= 1;

    /* add "behind plane" child nodes */
    pinfo = score_next_child_node_plane(bsp, cinfo, pinfo_all, pinfo_idx, pinfo_count, true);
    /* if NULL means an empty child node (we don't store empty nodes) */
    if (pinfo != NULL) {
        add_plane_to_bsp_recursive(
            bsp, cinfo, pinfo_all,
            (unsigned short)(pinfo->collision_idx * PLANE_COUNT_IN_COLLISION
                             + pinfo->plane_idx),
            pinfo_count, node_idx
#if defined(ENGINE_DEBUG_TOOLS)
            ,
            curr_depth
#endif
        );
        node->front_child_idx =
            (*node_idx); /* reinit with changed number of "behind" child nodes */
    }

    pinfo = score_next_child_node_plane(bsp, cinfo, pinfo_all, pinfo_idx, pinfo_count, false);
    if (pinfo != NULL) {
        add_plane_to_bsp_recursive(
            bsp, cinfo, pinfo_all,
            (unsigned short)(pinfo->collision_idx * PLANE_COUNT_IN_COLLISION
                             + pinfo->plane_idx),
            pinfo_count, node_idx
#if defined(ENGINE_DEBUG_TOOLS)
            ,
            curr_depth
#endif
        );
    }
}

void
bsp_regenerate(te_bsp* bsp) {
    te_bsp_collision_info* cinfo;
    te_bsp_plane_info* pinfo;
    te_bsp_plane_info* root_plane_info;
    te_vec3 plane_centers[PLANE_COUNT_IN_COLLISION];
    const float half = 0.5f; /* same as collision's box geometry */
    unsigned short i, j, node_idx, pinfo_idx, pinfo_count;

    if (!bsp->outdated || bsp->collision_count == 0) {
        return;
    }

    vec3_set(half, 0.0f, 0.0f, plane_centers[0]);
    vec3_set(0.0f, 0.0f, half, plane_centers[1]);
    vec3_set(-half, 0.0f, 0.0f, plane_centers[2]);
    vec3_set(0.0f, 0.0f, -half, plane_centers[3]);
    vec3_set(0.0f, half, 0.0f, plane_centers[4]);
    vec3_set(0.0f, -half, 0.0f, plane_centers[5]);

    cinfo = malloc(sizeof(te_bsp_collision_info) * bsp->collision_count);

    /* precalculate collision info */
    for (i = 0; i < bsp->collision_count; i++) {
        te_mat4 world_mat;
        calc_world_mat(bsp->collisions[i], world_mat);
        for (j = 0; j < PLANE_COUNT_IN_COLLISION; j++) {
            te_vec4 pos;
            te_vec4 dir;
            vec3_copy(plane_centers[j], pos);
            vec3_copy(plane_centers[j], dir);
            pos[3] = 1.0f;
            dir[3] = 0.0f;

            mat4_mulv(world_mat, pos, pos);
            mat4_mulv(world_mat, dir, dir);

            cinfo[i].planes_world[j] = plane_shape_create(dir, pos);
        }
    }

    /* setup plane info */
    pinfo_count = bsp->collision_count * PLANE_COUNT_IN_COLLISION;
    pinfo = malloc(sizeof(te_bsp_plane_info) * pinfo_count);

    /* find the root node's plane, we want a balanced tree so the best root is the plane
     * that has roughly equal number of items on both sides (score of 0) */
    {
        te_bsp_plane_info* plane_info;
        te_plane_shape* curr_plane;
        te_plane_shape* other_plane;
        te_vec3 point;
        int abs_score;
        unsigned short i2, j2;
        short best_score;
        short curr_score;

        root_plane_info = NULL;
        best_score = 0xFF;

        for (i = 0; i < bsp->collision_count; i++) {
            for (j = 0; j < PLANE_COUNT_IN_COLLISION; j++) {
                curr_score = 0;

                /* init plane info */
                plane_info = &pinfo[i * PLANE_COUNT_IN_COLLISION + j];
                plane_info->collision_idx = i;
                plane_info->plane_idx = (unsigned char)j;

                curr_plane = &cinfo[i].planes_world[j];

                for (i2 = 0; i2 < bsp->collision_count; i2++) {
                    for (j2 = 0; j2 < PLANE_COUNT_IN_COLLISION; j2++) {
                        if (i == i2 && j == j2) {
                            continue;
                        }

                        other_plane = &cinfo[i2].planes_world[j2];

                        vec3_copy(other_plane->normal, point);
                        vec3_muls(point, other_plane->distance, point);

                        curr_score += plane_shape_test_point(curr_plane, point) ? 1 : -1;
                    }
                }

                abs_score = abs(curr_score);
                if (abs_score < best_score) {
                    best_score = (short)abs_score;
                    root_plane_info = plane_info;
                }
            }
        }
    }

    bsp->node_count = 1 + (bsp->collision_count * PLANE_COUNT_IN_COLLISION) * 2;
    free(bsp->nodes);
    bsp->nodes = malloc(sizeof(te_bsp_node) * bsp->node_count);

#if defined(ENGINE_DEBUG_TOOLS)
    bsp->max_depth = 0;
#endif

    node_idx = 0;
    pinfo_idx =
        root_plane_info->collision_idx * PLANE_COUNT_IN_COLLISION + root_plane_info->plane_idx;
    add_plane_to_bsp_recursive(
        bsp, cinfo, pinfo, pinfo_idx, &pinfo_count, &node_idx
#if defined(ENGINE_DEBUG_TOOLS)
        ,
        0
#endif
    );

    free(cinfo);
    free(pinfo);

    bsp->outdated = false;
}

static te_collision*
cast_ray_test_node_recursive(
    te_bsp* bsp, te_bsp_ray_cast_context* ctx, te_vec3 from, te_vec3 to) {
    te_plane_shape* plane;
    te_bsp_node* node;
    float t1, t2;

    node = &bsp->nodes[ctx->node_idx];
    plane = &node->plane_world;

    t1 = vec3_dot(plane->normal, from) - plane->distance;
    t2 = vec3_dot(plane->normal, to) - plane->distance;

#if defined(DEBUG)
    if ((node->front_child_idx > ctx->node_idx + ctx->nodes_left)
        || (node->front_child_idx < ctx->node_idx)) {
        log_error_fmt(
            __FILE__, __LINE__,
            "BSP error: unexpected state, front_idx: %u, node_idx: %u, left: %u, nodes: %u",
            (unsigned int)node->front_child_idx, (unsigned int)ctx->node_idx,
            (unsigned int)ctx->nodes_left, (unsigned int)bsp->node_count);
        abort();
    }
#endif

    if (t1 >= 0.0f && t2 >= 0.0f) {
        /* both points in front of the plane */
        if (node->front_child_idx == ctx->node_idx + ctx->nodes_left) {
            /* no further splits - no collision */
            return NULL;
        }
        ctx->nodes_left -= node->front_child_idx - ctx->node_idx;
        ctx->node_idx = node->front_child_idx;
        return cast_ray_test_node_recursive(bsp, ctx, from, to);
    } else if (t1 < 0.0f && t1 < 0.0f) {
        /* both points behind the plane */
        ctx->node_idx += 1;
        if (node->front_child_idx == ctx->node_idx) {
            /* no further splits - inside collision */
            vec3_copy(plane->normal, ctx->out_hit_normal);
            vec3_muls(ctx->out_hit_normal, plane->distance, ctx->hit_pos);
            return bsp->collisions[node->collision_idx];
        }
        ctx->nodes_left = node->front_child_idx - ctx->node_idx;
        return cast_ray_test_node_recursive(bsp, ctx, from, to);
    } else {
        /* points on different sides of the plane, find intersection point on the plane and split this into 2 ray casts */
        te_collision* hit;
        te_vec3 mid, half_line;
        unsigned short nodes_left, node_idx;

        /* save original values that we might overwrite later */
        node_idx = ctx->node_idx;
        nodes_left = ctx->nodes_left;

        vec3_sub(to, from, half_line);
        vec3_muls(half_line, 0.5f, half_line);

        vec3_copy(from, mid);
        vec3_add(mid, half_line, mid);

        if (t1 >= 0.0f) {
            /* `from` is in front of the plane */
            if (node->front_child_idx != ctx->node_idx + ctx->nodes_left) {
                /* have further splits */

                /* check "front plane" ray cast: from - mid */
                ctx->nodes_left -= node->front_child_idx - ctx->node_idx;
                ctx->node_idx = node->front_child_idx;
                hit = cast_ray_test_node_recursive(bsp, ctx, from, mid);
                if (hit != NULL) {
                    return hit;
                }

                /* restore values */
                ctx->nodes_left = nodes_left;
                ctx->node_idx = node_idx;
            } /* else: front plane has no splits - empty space with no hits, continue and check "mid - to" path */

            /* check "behind plane" ray cast: mid - to */
            ctx->node_idx += 1;
            if (node->front_child_idx == ctx->node_idx) {
                /* no further splits - this part of the ray got inside collision */
                vec3_copy(mid, ctx->hit_pos);
                vec3_copy(plane->normal, ctx->out_hit_normal);
                return bsp->collisions[node->collision_idx];
            }
            ctx->nodes_left = node->front_child_idx - ctx->node_idx;
            return cast_ray_test_node_recursive(bsp, ctx, mid, to);
        } else {
            /* `from` is behind the plane */

            /* check "behind plane" ray cast: from - mid */
            ctx->node_idx += 1;
            if (node->front_child_idx == ctx->node_idx) {
                /* no further splits - starting from inside of the collision */
                vec3_copy(mid, ctx->hit_pos);
                vec3_copy(plane->normal, ctx->out_hit_normal);
                return bsp->collisions[node->collision_idx];
            }
            ctx->nodes_left = node->front_child_idx - ctx->node_idx;
            hit = cast_ray_test_node_recursive(bsp, ctx, from, mid);
            if (hit != NULL) {
                return hit;
            }

            ctx->nodes_left = nodes_left;
            ctx->node_idx = node_idx;

            /* check "front plane" ray cast: mid - to */
            if (node->front_child_idx != ctx->node_idx + ctx->nodes_left) {
                ctx->nodes_left -= node->front_child_idx - ctx->node_idx;
                ctx->node_idx = node->front_child_idx;
                hit = cast_ray_test_node_recursive(bsp, ctx, mid, to);
                if (hit != NULL) {
                    return hit;
                }
            } /* else: front of the plane has no splits - empty space with no hits */
            return NULL;
        }
    }
}

te_collision*
bsp_cast_ray(te_bsp* bsp, te_vec3 from, te_vec3 to, te_vec3 out_hit_normal) {
    te_bsp_ray_cast_context* ctx;
    te_collision* hit;
    te_vec3 from2, to2;

    if (bsp->outdated) {
        /* collision indices (in nodes) are invalid */
        log_error(
            __FILE__, __LINE__, "can't cast a ray on an outdated BSP, regenerate the BSP");
        abort();
    }

    if (bsp->node_count == 0) {
        return NULL;
    }

    ctx = &bsp->ray_cast_ctx;
    vec3_copy(from, from2);
    vec3_copy(to, to2);
    vec3_zero(ctx->out_hit_normal);
    ctx->node_idx = 0;
    ctx->nodes_left = bsp->node_count;

    hit = cast_ray_test_node_recursive(bsp, ctx, from2, to2);
    if (hit != NULL) {
        vec3_copy(ctx->hit_pos, to);
        vec3_copy(ctx->out_hit_normal, out_hit_normal);
    }
    return hit;
}

unsigned int
bsp_get_node_count(te_bsp* bsp) {
    return bsp->node_count;
}

#if defined(ENGINE_DEBUG_TOOLS)
unsigned int
bsp_get_max_depth(te_bsp* bsp) {
    return bsp->max_depth = bsp->max_depth;
}
#endif
