/// 
//  mandel.c
//  Based on example code found here:
//  https://users.cs.fiu.edu/~cpoellab/teaching/cop4610_fall22/project3.html
//
//  Converted to use jpg instead of BMP and other minor changes
//  
///
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include "jpegrw.h"
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <string.h>
#include <pthread.h>
// local routines
static int iteration_to_color( int i, int max );
static int iterations_at_point( double x, double y, int max );
static int compute_image( imgRawImage *img, double xmin, double xmax,
									double ymin, double ymax, int max, int threads );
static void show_help();
//struct for passing data to threads
typedef struct {
	imgRawImage *img;
	double xmin;
	double xmax;
	double ymin;
	double ymax;
	int max;
	unsigned int first_row;
	unsigned int end_row;
} compute_task;

static void *compute_rows(void *arg); //compute a range of rows in the Mandelbrot image. arg is a pointer to the tasks array


int main( int argc, char *argv[] )
{
	int images = 50;
	char c;
	int children;
	children = 4;
	int threads = 1;
	// These are the default configuration values used
	// if no command line arguments are given.
	char outfile[50] = "mandel.jpg";
	double xcenter = 0;
	double ycenter = 0;
	double xscale = 4;
	double yscale = 0; // calc later
	int    image_width = 1000;
	int    image_height = 1000;
	int    max = 1000;

	// For each command line argument given,
	// override the appropriate configuration value.

	while((c = getopt(argc,argv,"x:y:s:W:H:m:o:h:c:t:"))!=-1) {
		switch(c) 
		{
			case 'x':
				xcenter = atof(optarg);
				break;
			case 'y':
				ycenter = atof(optarg);
				break;
			case 's':
				xscale = atof(optarg);
				break;
			case 'W':
				image_width = atoi(optarg);
				break;
			case 'H':
				image_height = atoi(optarg);
				break;
			case 'm':
				max = atoi(optarg);
				break;
			case 'o':
				strcpy(optarg, outfile);
				break;
			case 'h':
				show_help();
				exit(1);
				break;
			case 'c': //added for lab 11
				children = atoi(optarg);
				break;
			case 't': //added for lab 11
				threads = atoi(optarg);
				break;
		}
	}

	if (threads < 1) {
		fprintf(stderr, "Thread count must be positive\n");
		return 1;
	}
    
	int ch = 0; //child num 0 is parent
	pid_t pid = 1;
	//make children processes
	for(int i = 0; i< children; i ++) {
		if(pid != 0) {
			pid = fork();
		}
		if(pid == 0) {
			ch = i + 1;
			break;
		}
	}
    int workers = children + 1; // children plus the parent
	int base = images / workers;
	int rem = images % workers;
	//give remaining images to the first workers
	int start = ch * base + (ch < rem ? ch : rem); //starting image for the worker adds rem to start if the worker
	int count = base + (ch < rem ? 1 : 0); 

	for (int i = start; i < start + count; i++) {
    // generate image i

		//change x scale to scale the images
		xscale = 2.5 - 0.01*i;
		snprintf(outfile, sizeof(outfile), "mandel%d.jpg", i);
	// Calculate y scale based on x scale (settable) and image sizes in X and Y (settable)
	yscale = xscale / image_width * image_height;

	// Display the configuration of the image.
	printf("mandel: x=%lf y=%lf xscale=%lf yscale=%1f max=%d outfile=%s\n",xcenter,ycenter,xscale,yscale,max,outfile);

	// Create a raw image of the appropriate size.
	imgRawImage* img = initRawImage(image_width,image_height);
	
	// Fill it with a black
	setImageCOLOR(img,0);

	// Compute the Mandelbrot image
	
	if (compute_image(img,xcenter-xscale/2,xcenter+xscale/2,
			ycenter-yscale/2,ycenter+yscale/2,max,threads) != 0) {
		freeRawImage(img);
		return 1;
	}
	
	// Save the image in the stated file.
	storeJpegImageFile(img,outfile);

	// free the mallocs
	freeRawImage(img);
    }
	if (ch == 0) {
    for (int i = 0; i < children; i++) {
        if (wait(NULL) == -1) {
           	perror("wait");
            return 1;
        }
    	}
	}	
	return 0;
}




/*
Return the number of iterations at point x, y
in the Mandelbrot space, up to a maximum of max.
*/

int iterations_at_point( double x, double y, int max )
{
	double x0 = x;
	double y0 = y;

	int iter = 0;

	while( (x*x + y*y <= 4) && iter < max ) {

		double xt = x*x - y*y + x0;
		double yt = 2*x*y + y0;

		x = xt;
		y = yt;

		iter++;
	}

	return iter;
}

/*
Compute an entire Mandelbrot image, writing each point to the given bitmap.
Scale the image to the range (xmin-xmax,ymin-ymax), limiting iterations to "max"
*/
//handles the creation of threads and the distribution of rows to each thread as of lab 12
int compute_image(imgRawImage* img, double xmin, double xmax, double ymin, double ymax,
		int max, int threads) //added threads for lab 12
{
	if (threads < 1 || (*img).height == 0) {
		fprintf(stderr, "Cannot compute image with zero rows or threads\n");
		return -1;
	}
	//changed img -> to (*img). because its im used to it
	unsigned int thread_count = (unsigned int)threads;
	if (thread_count > (*img).height) { //allow at most one thread per row
		thread_count = (*img).height;
	}

	pthread_t *thread_ids = malloc(thread_count * sizeof(*thread_ids)); // allocate an array of thread IDs
	compute_task *tasks = malloc(thread_count * sizeof(*tasks)); // allocate an array of compute_task structs for each thread
	if (thread_ids == NULL || tasks == NULL) { //check if malloc failed
		fprintf(stderr, "Unable to allocate image worker data\n");
		free(thread_ids);
		free(tasks);
		return -1;
	}
	//using unsigned int to avoid negative values for rows and thread counts
	unsigned int base_rows = (*img).height / thread_count;
	unsigned int extra_rows = (*img).height % thread_count;
	unsigned int next_row = 0;
	unsigned int created = 0;
	int failed = 0;
	//make threads to compute rows of the image
	for (unsigned int i = 0; i < thread_count; i++) {
		unsigned int row_count = base_rows + (i < extra_rows ? 1 : 0); //same as for children give extra rows to the first threads
		tasks[i].img = img; //set the image pointer for this thread it is the same for all threads so all threads are writing to the same image
		tasks[i].xmin = xmin;
		tasks[i].xmax = xmax;
		tasks[i].ymin = ymin;
		tasks[i].ymax = ymax;
		tasks[i].max = max;
		tasks[i].first_row = next_row; //set the first row for this thread
		tasks[i].end_row = next_row + row_count; //set the end row for this thread
		next_row += row_count; //update the next row for the next thread

		int error = pthread_create(&thread_ids[i], NULL, compute_rows, &tasks[i]); //compute rows using threads
		if (error != 0) { //check if a thread failed to create
			fprintf(stderr, "pthread_create: %s\n", strerror(error));
			failed = 1;
			break;
		}
		created++;
	}
	//wait for all threads to finish
	for (unsigned int i = 0; i < created; i++) {
		int error = pthread_join(thread_ids[i], NULL);
		if (error != 0) {
			fprintf(stderr, "pthread_join: %s\n", strerror(error));
			failed = 1;
		}
	}
	//free mem
	free(thread_ids);
	free(tasks);
	return failed ? -1 : 0; //if any thread failed, return -1, otherwise return 0
}
//what threads will run to compute the rows of the image
static void *compute_rows(void *arg) //compute a range of rows in the Mandelbrot image. arg is a pointer to the tasks array
{
	compute_task *task = arg;

	unsigned int width = (*(*task).img).width;
	unsigned int height = (*(*task).img).height;

	for (unsigned int j = (*task).first_row; j < (*task).end_row; j++) {
		for (unsigned int i = 0; i < width; i++) {
			//new compution of x and y based on the row and column of the pixel using struct values
			double x = (*task).xmin + i * ((*task).xmax - (*task).xmin) / width;
			double y = (*task).ymin + j * ((*task).ymax - (*task).ymin) / height;
			int iters = iterations_at_point(x, y, (*task).max);
			setPixelCOLOR((*task).img, i, j, iteration_to_color(iters, (*task).max));
		}
	}
	return NULL;
}


/*
Convert a iteration number to a color.
Here, we just scale to gray with a maximum of imax.
Modify this function to make more interesting colors.
*/
int iteration_to_color( int iters, int max )
{
	int color = 0xFFFFFF*iters/(double)max;
	return color;
}


// Show help message
void show_help()
{
	printf("Use: mandel [options]\n");
	printf("Where options are:\n");
	printf("-m <max>    The maximum number of iterations per point. (default=1000)\n");
	printf("-x <coord>  X coordinate of image center point. (default=0)\n");
	printf("-y <coord>  Y coordinate of image center point. (default=0)\n");
	printf("-s <scale>  Scale of the image in Mandlebrot coordinates (X-axis). (default=4)\n");
	printf("-W <pixels> Width of the image in pixels. (default=1000)\n");
	printf("-H <pixels> Height of the image in pixels. (default=1000)\n");
	printf("-o <file>   Set output file. (default=mandel.bmp)\n");
	printf("-c <count>  Number of child processes. (default=13)\n");
	printf("-t <count>  Number of threads per process. (default=1)\n");
	printf("-h          Show this help text.\n");
	printf("\nSome examples are:\n");
	printf("mandel -x -0.5 -y -0.5 -s 0.2\n");
	printf("mandel -x -.38 -y -.665 -s .05 -m 100\n");
	printf("mandel -x 0.286932 -y 0.014287 -s .0005 -m 1000\n\n");
}
