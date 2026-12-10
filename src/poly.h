#pragma once
#include "types.h"

// What the last polyhedron was drawn with (Poly_RunFrame), for the sharp
// redraw of hd_triforce.c
typedef struct PolyDrawn {
  bool valid;
  uint8 model, a, b, base_x, base_y, config1;
  uint16 depth;
} PolyDrawn;
extern PolyDrawn g_poly_drawn;
void Poly_GetModel(int m, const int8 **vtx, int *num_vtx, const uint8 **polys, int *num_polys);

uint16 Poly_Divide(uint16 a, uint16 b);
void Poly_RunFrame();
void Polyhedral_SetShapePointer();
void Polyhedral_SetRotationMatrix();
void Polyhedral_OperateRotation();
void Polyhedral_RotatePoint();
void Polyhedral_ProjectPoint();
void Polyhedral_DrawPolyhedron();
void Polyhedral_SetForegroundColor();
int16 Polyhedral_CalculateCrossProduct();
void Polyhedral_SetColorMask(int c);
void Polyhedral_EmptyBitMapBuffer();
void Polyhedral_DrawFace();
void Polyhedral_FillLine();
bool Polyhedral_SetLeft();
bool Polyhedral_SetRight();
