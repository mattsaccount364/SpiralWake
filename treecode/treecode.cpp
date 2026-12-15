// PHY 411-506 Computational Physics II Spring 2003
// treecode.cpp

#include "stdafx.h"
#include <iostream>
#include <cstdlib>
#include <cmath>
#include <complex>
#include <ctime>
#include <list>

using namespace std;

int N = 1000;              // number of charges
double L = 10;             // side of square region containing charges
complex<double> *z;        // positions of particles
double *q;                 // charges of particles
complex<double> Epot;      // total potential energy of system

int levels;                // number of levels of subdivision
list<int> **boxList;       // 2-D array of lists of particle indexes
int M = 1;                 // maximum order of multipole expansion
complex<double> *a;        // complex multipole moments in a box

// function declarations
int boxesEachDirection(int level); // number of boxes at a given level
void sortBodies(int level);        // sorts and stores indexes by box
void computeMoments(int level);    // finds multipole moments for a box

void initialize() {

    // allocate arrays
    z = new complex<double> [N];
    q = new double [N];

    // place particles with random charges at random locations
    for (int i = 0; i < N; i++) {
        q[i] = 2 * rand() / double(RAND_MAX) - 1;
        double x = L * rand() / double(RAND_MAX);
        double y = L * rand() / double(RAND_MAX);
        z[i] = complex<double>(x, y);
    }

    // compute number of levels
    levels = 0;
    int boxes = 1;
    while (boxes < N) {
        boxes *= 4;
        ++levels;
    }

    int B = boxesEachDirection(levels);

    // allocate memory for lists
    boxList = new list<int>* [B];
    for (int i = 0; i < B; i++)
        boxList[i] = new list<int> [B];
    // allocate memory for multipole moments
    a = new complex<double> [M + 1];

}

int boxesEachDirection(int level) {

    // find number of boxes in each direction
    int B = 1;
    for (int i = 0; i < level; i++)
        B *= 2;

    return B;
}

void sortBodies(int level) {

    int B = boxesEachDirection(level);

    // clear any lists previously constructed
    for (int i = 0; i < B; i++)
        for (int j = 0; j < B; j++)
            boxList[i][j].clear();

    // add particle indexes to list
    for (int n = 0; n < N; n++) {
        int i = int(z[n].real() / L * B);
        int j = int(z[n].imag() / L * B);
        boxList[i][j].push_front(n);
    }

} 

void computeMoments(int B, int i, int j) {

    // find center of box
    complex<double> zCenter(i + 0.5, j + 0.5);
    zCenter *= L / B;

    // zero moments
    for (int m = 0; m <= M; m++)
        a[m] = 0;

    // loop over particles in box
    list<int>::const_iterator pos;
    for (pos = boxList[i][j].begin(); pos != boxList[i][j].end(); pos++) {
        int n = *pos;
        a[0] += q[n];
        complex<double> zn = z[n] - zCenter;
        complex<double> zk = zn;
        for (int k = 1; k <= M; k++) {
            a[k] += q[n] * zk / (double) k;
            zk *= zn;
         }
    }

}
void processInteractionLists(int B, int i, int j) {

    // find center of box
    complex<double> zCenter(i + 0.5, j + 0.5);
    zCenter *= L / B;

    // find interaction list
    int i0 = (i / 2) * 2 - 2;
    int j0 = (j / 2) * 2 - 2;
    for (int i1 = i0; i1 < i0 + 6; i1++) {
        if (i1 < 0 || i1 >= B)                  // outside system volume
            continue;
        for (int j1 = j0; j1 < j0 + 6; j1++) {
            if (j1 < 0 || j1 >= B)              // outside system volume
                continue;
            // exclude near neighbors
            if ( (i - i1) * (i - i1) < 2 && (j - j1) * (j - j1) < 2 ) 
                continue;

            // interact moments in box ij with charges in box i1,j1
            list<int>::const_iterator pos;
            for (pos = boxList[i1][j1].begin();
                    pos != boxList[i1][j1].end(); pos++) {
                int n = *pos;
                complex<double> dz = z[n] - zCenter;
                Epot += q[n] * a[0] * log(dz);
                complex<double> dzk = dz;
                for (int k = 1; k <= M; k++) {
                    Epot -= q[n] * a[k] / dzk;
                    dzk *= dz;
                }
            }
        }
    }

}

void computeEpot() {

    // initialize to zero
    Epot = complex<double>(0, 0);

    // iterate over levels
    for (int level = 2; level <= levels; level++) {

        sortBodies(level);

        // loop over boxes
        int B = boxesEachDirection(level);
        for (int i = 0; i < B; i++) 
            for (int j = 0; j < B; j++) {
                computeMoments(B, i, j);
                processInteractionLists(B, i, j);
            }
    }

    // near neighbor interactions at deepest level
    int B = boxesEachDirection(levels);
    for (int i = 0; i < B; i++) 
    for (int j = 0; j < B; j++) {
        for (int k = i - 1; k <= i + 1; k++)
        for (int l = j - 1; l <= j + 1; l++) {
            if (k < 0 || k >= B || l < 0 || l >= B)  // outside system volume
                continue;
            list<int>::const_iterator p1, p2;
            for (p1 = boxList[i][j].begin(); p1 != boxList[i][j].end(); p1++)
            for (p2 = boxList[k][l].begin(); p2 != boxList[k][l].end(); p2++) {
                int n1 = *p1;
                int n2 = *p2;
                if (n1 != n2)
                    Epot += q[n1] * q[n2] * log(z[n1] - z[n2]);
            }
        }
    }

    Epot /= 2;
}

int _tmain(int argc, char *argv[]) {

    if (argc > 1)
        N = atoi(argv[1]);
    if (argc > 2)
        L = atof(argv[2]);
    cout << "Number of charges  = " << N << endl;
    cout << "Side of square box = " << L << endl;

    initialize();
    clock_t t0 = clock();
    computeEpot();
    clock_t t1 = clock();
    cout.precision(16);
    cout << "  Potential energy = " << Epot << endl;
    cout << "          CPU time = " << double(t1 - t0) / CLOCKS_PER_SEC 
         << " sec" << endl;

}

