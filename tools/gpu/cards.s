// A picture of cards with round, smooth corners, worked out for every point: what Firefox spends most of its time on. s[0:1] picture, s2 width; s4 and s5 number of the group, 64 points in a row each.
    s_lshl_b32 s6, s4, 6
    v_add_u32 v1, s6, v0                // x
    v_cvt_f32_u32 v2, v1
    v_add_f32 v2, 0.5, v2
    v_cvt_f32_u32 v3, s5
    v_add_f32 v3, 0.5, v3               // y
    v_mul_f32 v4, 0x3b4ccccd, v2        // 1/320: a card is 320 wide with its margin
    v_mul_f32 v5, 0x3b360b61, v3        // 1/360
    v_fract_f32 v6, v4
    v_fract_f32 v7, v5
    v_floor_f32 v8, v4
    v_mul_f32 v9, 0x43a00000, v6        // 320
    v_add_f32 v9, 0xc3200000, v9        // -160
    v_and_b32 v9, 0x7fffffff, v9
    v_add_f32 v9, 0xc2e80000, v9        // -116
    v_mul_f32 v10, 0x43b40000, v7       // 360
    v_add_f32 v10, 0xc3340000, v10      // -180
    v_and_b32 v10, 0x7fffffff, v10
    v_add_f32 v10, 0xc2fc0000, v10      // -126
    v_max_f32 v11, v9, v10
    v_min_f32 v11, 0, v11
    v_max_f32 v12, 0, v9
    v_max_f32 v13, 0, v10
    v_mul_f32 v12, v12, v12
    v_mul_f32 v13, v13, v13
    v_add_f32 v12, v12, v13
    v_sqrt_f32 v12, v12
    v_add_f32 v11, v11, v12             // distance from the corner
    v_sub_f32 v11, 0x41c40000, v11      // 24.5
    v_max_f32 v11, 0, v11
    v_min_f32 v11, 1.0, v11             // how much of the point is covered
    v_mov_b32 v14, 0x3d4ccccd           // behind: 0.05, 0.07 + y / 10800, 0.13 + y / 6353
    v_mul_f32 v15, 0x38c22e45, v3
    v_add_f32 v15, 0x3d8f5c29, v15
    v_mul_f32 v16, 0x39250dff, v3
    v_add_f32 v16, 0x3e051eb8, v16
    v_mul_f32 v17, 0x3e051eb8, v8       // card: 0.2 + 0.13 n, 0.35 + 0.5 y, 0.9 - 0.12 n
    v_add_f32 v17, 0x3e4ccccd, v17
    v_mul_f32 v18, 0.5, v7
    v_add_f32 v18, 0x3eb33333, v18
    v_mul_f32 v19, 0x3df5c28f, v8
    v_sub_f32 v19, 0x3f666666, v19
    v_sub_f32 v17, v17, v14
    v_sub_f32 v18, v18, v15
    v_sub_f32 v19, v19, v16
    v_mul_f32 v17, v17, v11
    v_mul_f32 v18, v18, v11
    v_mul_f32 v19, v19, v11
    v_add_f32 v17, v17, v14
    v_add_f32 v18, v18, v15
    v_add_f32 v19, v19, v16
    v_mul_f32 v17, 0x437f0000, v17
    v_mul_f32 v18, 0x437f0000, v18
    v_mul_f32 v19, 0x437f0000, v19
    v_add_f32 v17, 0.5, v17
    v_add_f32 v18, 0.5, v18
    v_add_f32 v19, 0.5, v19
    v_cvt_u32_f32 v17, v17
    v_cvt_u32_f32 v18, v18
    v_cvt_u32_f32 v19, v19
    v_lshlrev_b32 v17, 16, v17
    v_lshlrev_b32 v18, 8, v18
    v_or_b32 v17, v17, v18
    v_or_b32 v17, v17, v19
    v_or_b32 v17, 0xff000000, v17
    s_mul_i32 s6, s5, s2
    v_add_u32 v1, s6, v1
    v_lshlrev_b32 v1, 2, v1
    global_store_dword v1, v17, s[0:1]
    s_endpgm
    .fill 64, 4, 0xbf800000             // the chip reads ahead
