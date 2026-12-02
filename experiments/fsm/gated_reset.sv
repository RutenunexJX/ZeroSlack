module gated_reset(input logic clk, reset, enable);
    typedef enum logic { OFF, ON } state_t;
    state_t state;
    always_ff @(posedge clk or posedge reset) begin
        if (reset) begin
            if (enable) state <= OFF;
        end else case (state)
            OFF: state <= ON;
            ON: state <= OFF;
        endcase
    end
endmodule

