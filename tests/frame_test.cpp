#include "frame.hpp"

int main(){

    Frame frame{2, 2, {0, 64,128, 255}};

    // Checks.
    if(frame.pixels.size() != 4){
        return 1;
    }

    if(frame.pixels[2] != 128){
        return 1;
    }

    return 0;
}