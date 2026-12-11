#ifndef STOCKBOARDTEMPERATURE_H
#define STOCKBOARDTEMPERATURE_H

#include "StockBoard.h"
#include <cmath>
#include <peripherals/TemperatureSensor.h>

// Coffee boiler or steam thermoblock NTC, read by the stock board; faults are raised by StockBoard itself.
class StockBoardTemperature : public TemperatureSensor {
  public:
    StockBoardTemperature(StockBoard *board, StockBoard::Channel channel) : board(board), channel(channel) {}

    float read() override {
        const float t = board->temperature(channel);
        return std::isnan(t) ? 0.0f : t;
    }
    bool isErrorState() override { return std::isnan(board->temperature(channel)); }
    void setup() override {}

  private:
    StockBoard *board;
    StockBoard::Channel channel;
};

#endif // STOCKBOARDTEMPERATURE_H
