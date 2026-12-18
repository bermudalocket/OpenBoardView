#ifndef __ANNOTATIONS
#define __ANNOTATIONS

#include <string>
#include <vector>

class BoardState;

struct Annotation {
	int id;
	int side;
	std::string note, net, part, pin;
	double x, y;    // pin anchor (board coords)
	double lx, ly;  // label box center (board coords, independently movable)
	int align;       // 0=left 1=center 2=right
	bool hovered;
	// Screen-space cache, updated each frame by DrawAnnotations (not persisted)
	float box_x0 = 0, box_y0 = 0, box_x1 = 0, box_y1 = 0;
};

struct Annotations {
	BoardState *boardState = nullptr;
	bool debug = false;
	std::vector<Annotation> annotations;

	void Bind(BoardState *state);
	int Load(void);
	int Close(void);
	void Remove(int id);
	void Add(int side, double x, double y, double lx, double ly, int align,
	         const char *net, const char *part, const char *pin, const char *note);
	void Update(int id, const char *note);
	void UpdatePosition(int id, double lx, double ly);
	void UpdateAlign(int id, int align);
	void GenerateList(void);
};

#endif
