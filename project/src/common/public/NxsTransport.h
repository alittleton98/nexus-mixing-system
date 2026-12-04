/*
Primary linear timing mechanism for the sound engine.This is used to keep track of the current time in the game and the current position of the transport.This is used for scheduling events that need to happen at a specific time in the future( e.g.a sound effect that needs to be played at a specific time in the future )
Transport jobs are run on their own thread and are not always running
*/
#pragma once